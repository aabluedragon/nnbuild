#include "netcontent.h"
#include "nnbbots.h"

#include "duke3d.h"
#include "cmdline.h"
#include "crc32.h"
#include "grpscan.h"
#include "oldnet.h"
#include "nnbloadui.h"
#include "nnbdownload.h"
#ifdef __EMSCRIPTEN__
# include <emscripten.h>
# include "nnbwebwait.h"
#endif

#include <array>
#include <chrono>
#include <dirent.h>
#include <thread>
#include <vector>

namespace {

constexpr int chunkSize = NNB_XFER_CHUNK;
constexpr int fileSendWindow = 128;
constexpr int contentProtocol = 1;
constexpr int fileHeaderSize = NNB_XFER_OFFER_HEAD;
constexpr int idleTimeout = 20000;

enum ContentKind { Pack, UserMap, LooseFile };
enum FileReply { NeedFile = NNB_XFER_NEED, HaveFile = NNB_XFER_HAVE, FileSaved = NNB_XFER_SAVED, FileRejected = NNB_XFER_REJECTED };

struct ContentFile
{
    std::string name;
    int size = 0;
    uint32_t crc = 0;
    uint32_t bundleCrc = 0;
    int bundleSize = 0;
    ContentKind kind = UserMap;
};

struct MapAsset
{
    std::string path;
    ContentFile file;
};

struct IncomingFile
{
    nnb_download_t download;
    ContentFile file;
};

IncomingFile incoming;
std::vector<std::string> startupPacks;
bool receivingStartup, sendingStartup;
bool startupComplete;
int32_t startupBaseCrc;
uint32_t startupKeepalive;

int replySlot = -1, fileReply = -1;
uint32_t outgoingId, lastContentProgress;

char const *basenameOf(char const *path) { return NNB_XferBaseName(path); }

bool hasExtension(char const *path, char const *extension)
{
    char const *dot = Bstrrchr(basenameOf(path), '.');
    return dot && !Bstrcasecmp(dot, extension);
}

bool validName(std::string const &name) { return NNB_XferValidName(name.c_str()); }

buildvfs_kfd openContent(char const *path) { return NNB_XferOpen(path); }

bool identifyFile(buildvfs_kfd handle, ContentFile &file)
{
    int32_t size = 0;
    uint32_t crc = 0;
    if (!NNB_XferIdentify(handle, &size, &crc))
        return false;
    file.size = size;
    file.crc = crc;
    return true;
}

bool matchesFile(std::string const &path, ContentFile const &file) { return NNB_XferMatches(path.c_str(), file.size, file.crc); }

std::string cacheDirectory(ContentFile const &file, bool create = false)
{
    auto const crc = file.bundleSize ? file.bundleCrc : file.crc;
    auto const size = file.bundleSize ? file.bundleSize : file.size;
    return NNB_CacheDirectory(crc, size, create);
}

std::string cachePath(ContentFile const &file)
{
    return cacheDirectory(file) + "/" + file.name;
}

buildvfs_FILE openCacheFile(ContentFile const &file, std::string &temp)
{
    cacheDirectory(file, true);
    // The temporary file is next to the destination, so a finished write is
    // published with one rename, also across server restarts.
    char name[BMAX_PATH];
    NNB_XferTempName(cachePath(file).c_str(), name, sizeof(name));
    temp = name;
    return buildvfs_fopen_write(temp.c_str());
}

bool publishCacheFile(std::string const &temp, std::string const &path) { return NNB_XferPublish(temp.c_str(), path.c_str()); }

bool copyToCache(buildvfs_kfd handle, ContentFile const &file)
{
    std::string const path = cachePath(file);
    if (matchesFile(path, file))
        return true;

    std::string temp;
    auto const stream = openCacheFile(file, temp);
    if (!stream)
        return false;

    std::array<char, 16384> block;
    bool ok = true;
    uint32_t crc = 0;
    for (int remaining = file.size; remaining > 0;)
    {
        int const count = min(remaining, static_cast<int>(block.size()));
        if (kread(handle, block.data(), count) != count ||
            buildvfs_fwrite(block.data(), 1, count, stream) != static_cast<size_t>(count))
        {
            ok = false;
            break;
        }
        crc = Bcrc32(block.data(), count, crc);
        remaining -= count;
    }
    ok = buildvfs_fclose(stream) == 0 && ok && crc == file.crc;
    if (ok && publishCacheFile(temp, path))
        return true;
    remove(temp.c_str());
    return false;
}

bool readMapAsset(std::string const &path, std::vector<MapAsset> &assets, const char *name = nullptr)
{
    ContentFile file;
    file.name = name ? name : basenameOf(path.c_str());
    if (!validName(file.name))
        return false;
    auto const fd = openContent(path.c_str());
    if (fd == buildvfs_kfd_invalid)
        return false;
    bool const valid = identifyFile(fd, file);
    kclose(fd);
    if (valid)
        assets.push_back({path, std::move(file)});
    return valid;
}

bool mapExtension(std::string const &name)
{
    static char const *const allowed[] = {
        ".map", ".mhk", ".art", ".ogg", ".flac", ".mid", ".mod", ".xm", ".it", ".s3m", ".mtm"
    };
    return std::any_of(std::begin(allowed), std::end(allowed),
        [&name](const char *ext) { return hasExtension(name.c_str(), ext); });
}

// The first GRP is the selected game's data. An unpacked copy of one of
// its ART banks can already be read by every client from that GRP.
bool isBaseArt(ContentFile const &file, int bank)
{
    char name[16];
    Bsnprintf(name, sizeof(name), "tiles%03d.art", bank);
    auto const fd = kopen4load(name, 1);
    if (fd == buildvfs_kfd_invalid)
        return false;
    ContentFile base;
    bool const identical = kfilelength(fd) == file.size && identifyFile(fd, base) && base.crc == file.crc;
    kclose(fd);
    return identical;
}

int artBankNumber(std::string const &name, std::string const &prefix, bool requireThreeDigits = false)
{
    int const digits = int(name.size()) - int(prefix.size()) - 4;
    if ((digits != 3 && (requireThreeDigits || digits != 2)) ||
        Bstrncasecmp(name.c_str(), prefix.c_str(), prefix.size()) || !hasExtension(name.c_str(), ".art"))
        return -1;
    int bank = 0;
    for (int digit = 0; digit < digits; ++digit)
    {
        char const c = name[prefix.size() + digit];
        if (c < '0' || c > '9')
            return -1;
        bank = bank * 10 + c - '0';
    }
    return bank;
}

std::vector<MapAsset> mapAssets(std::string const &path, bool cached)
{
    std::vector<MapAsset> assets;
    if (!hasExtension(path.c_str(), ".map") || !readMapAsset(path, assets))
        return assets;

    std::string const stem = path.substr(0, path.size() - 4);
    std::string loosePath, folder;
    std::vector<std::string> siblings;
    if (!cached && Net_ResolveContentPath(path.c_str(), loosePath))
    {
        folder = loosePath.substr(0, loosePath.find_last_of('/') + 1);
        if (auto const directory = opendir(folder.c_str()))
        {
            while (auto const entry = readdir(directory))
                if (entry->d_name[0] != '.')
                    siblings.emplace_back(entry->d_name);
            closedir(directory);
            std::sort(siblings.begin(), siblings.end());
        }
    }

    std::string const mapStem = basenameOf(stem.c_str());
    for (auto ext : {".mhk", ".ogg", ".flac", ".mid", ".mod", ".xm", ".it", ".s3m", ".mtm"})
    {
        std::string const name = mapStem + ext;
        auto const found = std::find_if(siblings.begin(), siblings.end(), [&name](std::string const &file) {
            return !Bstrcasecmp(file.c_str(), name.c_str());
        });
        if (found != siblings.end())
            readMapAsset(folder + *found, assets, name.c_str());
        else
            readMapAsset(stem + ext, assets);
    }

    if (siblings.empty())
    {
        for (int art = 0; art < MAXMAPARTFILES; ++art)
        {
            char suffix[12];
            Bsnprintf(suffix, sizeof(suffix), "_%02d.art", art);
            if (!readMapAsset(stem + suffix, assets))
                break;
        }
        return assets;
    }

    // Load loose TILESnnn first, game-named overrides next, and the map's
    // own overrides last. The cache uses Build's contiguous map ART names.
    std::string gameStem = basenameOf(G_GrpFile());
    gameStem = gameStem.substr(0, gameStem.find_last_of('.'));
    std::string const prefixes[] = { "tiles", gameStem + "_", mapStem + "_" };
    struct ArtBank { int family, bank; std::string name; };
    std::vector<ArtBank> banks;
    std::string const singleArt = mapStem + ".art";
    for (auto const &name : siblings)
    {
        // A loose single-bank map often ships as arena.map + arena.art.
        // Stage it under the engine's per-map naming convention, before
        // any numbered overrides. Never rename the operator's files.
        if (!Bstrcasecmp(name.c_str(), singleArt.c_str()) && artBankNumber(name, "tiles", true) < 0)
        {
            banks.push_back({2, -1, name});
            continue;
        }
        for (int family = ARRAY_SIZE(prefixes) - 1; family >= 0; --family)
        {
            int const bank = artBankNumber(name, prefixes[family], family == 0);
            if (bank >= 0)
            {
                banks.push_back({family, bank, name});
                break;
            }
        }
    }
    std::stable_sort(banks.begin(), banks.end(), [](ArtBank const &a, ArtBank const &b) {
        return a.family != b.family ? a.family < b.family : a.bank < b.bank;
    });

    int art = 0;
    for (auto const &bank : banks)
    {
        char suffix[12];
        Bsnprintf(suffix, sizeof(suffix), "_%02d.art", art);
        std::string const name = mapStem + suffix;
        if (!readMapAsset(folder + bank.name, assets, name.c_str()))
            return {};
        if (bank.family != 2 && isBaseArt(assets.back().file, bank.bank))
        {
            assets.pop_back();
            continue;
        }
        if (++art > MAXMAPARTFILES)
        {
            LOG_F(ERROR, "User map %s uses more than %d ART banks", path.c_str(), MAXMAPARTFILES);
            return {};
        }
        LOG_F(INFO, "Map companion art: %s as %s", bank.name.c_str(), name.c_str());
    }
    return assets;
}

bool findLocalFile(char const *directory, ContentFile const &file, std::string &path, int depth)
{
    if (depth > 6)
        return false;
    auto const dir = opendir(directory);
    if (!dir)
        return false;

    bool found = false;
    while (auto const entry = readdir(dir))
    {
        if (entry->d_name[0] == '.')
            continue;
        std::string const candidate = std::string(directory) + "/" + entry->d_name;
        if (candidate.size() >= BMAX_PATH)
            continue;
        if (!Bstrcasecmp(entry->d_name, file.name.c_str()) && matchesFile(candidate, file))
        {
            found = Net_ResolveContentPath(candidate.c_str(), path);
            if (found)
                break;
        }

#ifndef _WIN32
        struct stat info;
        if (lstat(candidate.c_str(), &info) != 0 || !S_ISDIR(info.st_mode))
            continue;
#else
        auto const attrs = GetFileAttributesA(candidate.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY) ||
            (attrs & FILE_ATTRIBUTE_REPARSE_POINT))
            continue;
#endif
        found = findLocalFile(candidate.c_str(), file, path, depth + 1);
        if (found)
            break;
    }
    closedir(dir);
    return found;
}

void sendReply(int slot, uint32_t id, FileReply reply)
{
    uint8_t packet[6];
    mmulti_sendpacket(slot, packet, NNB_XferPackReply(PACKET_TYPE_FILE_REPLY, id, (uint8_t)reply, packet));
}

void clearIncoming(void)
{
    incoming.download.clear();
    incoming = {};
}

void rememberPack(ContentFile const &file, std::string const &path)
{
    if (file.kind == Pack)
        startupPacks.emplace_back(path);
}

bool readMapKey(const char *map, unsigned &crc, int &size)
{
    int prefix = 0;
    return sscanf(map, "/netcache/%8x-%d/%n", &crc, &size, &prefix) == 2 && prefix && size > 0;
}

void receiveOffer(int slot, const char *packet, int length)
{
    if (length <= fileHeaderSize || length > fileHeaderSize + NNB_XFER_NAME_MAX)
        return;
    clearIncoming();

    nnb_xferoffer_t offer{};
    bool const parsed = NNB_XferParseOffer(reinterpret_cast<const uint8_t *>(packet), length, &offer);
    nnb_reader_t r = NNB_ReaderAt(packet, length, 1);
    uint32_t const id = NNB_Get32(&r);      // [type][id 4]... (glue/nnbxfer.h)
    ContentFile file;
    file.kind = static_cast<ContentKind>(offer.kind);
    file.size = offer.size;
    file.crc = offer.crc;
    unsigned const index = offer.index;
    unsigned const total = offer.total;
    file.bundleCrc = offer.bundleCrc;
    file.bundleSize = offer.bundleSize;
    file.name = offer.name;

    if (!parsed || !validName(file.name) ||
        (file.kind == Pack && (!receivingStartup || startupPacks.size() >= MAXNETMODFILES ||
                              !Net_ValidPackName(file.name.c_str()))) ||
        (file.kind == UserMap && (receivingStartup || file.bundleSize <= 0 || !mapExtension(file.name))) ||
        (file.kind != UserMap && file.bundleSize != 0) ||
        (file.kind == LooseFile && receivingStartup) ||
        (file.kind != Pack && file.kind != UserMap && file.kind != LooseFile))
    {
        sendReply(slot, id, FileRejected);
        return;
    }

    std::string path = cachePath(file);
    std::string existing;
    bool have = matchesFile(path, file);
    if (!have && file.kind == Pack && Net_ResolveContentPath(file.name.c_str(), existing))
        have = matchesFile(existing, file);
    if (!have && file.kind == Pack)
        have = findLocalFile(".", file, existing, 0);
    if (!have && file.kind == UserMap &&
        (matchesFile(file.name, file) || findLocalFile(".", file, existing, 0)))
    {
        auto const local = openContent(existing.empty() ? file.name.c_str() : existing.c_str());
        if (local != buildvfs_kfd_invalid)
        {
            have = copyToCache(local, file);
            kclose(local);
        }
        existing.clear();
    }

    if (have)
    {
        rememberPack(file, existing.empty() ? path : existing);
        LOG_F(INFO, "Using local %s (file %u of %u)", file.name.c_str(), index, total);
        sendReply(slot, id, HaveFile);
        return;
    }

    cacheDirectory(file, true);
    char const *game = FURY ? (G_FuryWithoutAftershock() ? "ionfury" : "ionfury_aftershock") :
                       WW2GI ? "wwiigi" : NAM ? "nam" : SHAREWARE ? "duke3d_shareware" :
                       g_scriptVersion == 13 ? "duke3d_registered" : "duke3d";
    if (!incoming.download.begin(offer, path.c_str(), game))
    {
        LOG_F(ERROR, "Could not open the download cache for %s", file.name.c_str());
        clearIncoming();
        sendReply(slot, id, FileRejected);
        return;
    }

    incoming.file = std::move(file);
    NNB_XferProgress(&incoming.download.in, g_lateJoinStatus, sizeof(g_lateJoinStatus), timerGetTicks());
    startwin_settitle(g_lateJoinStatus);
    g_lateJoinPercent = 0;
}

void receiveChunk(int slot, char const *packet, int length)
{
    nnb_reader_t r = NNB_ReaderAt(packet, length, 1);
    uint32_t const id = NNB_Get32(&r);      // [type][id 4]... (0 when short)
    int const result = NNB_XferInChunk(&incoming.download.in, reinterpret_cast<const uint8_t *>(packet), length);
    if (result == -2 || result == 0)
    {
        if (result == 0)
        {
            NNB_XferProgress(&incoming.download.in, g_lateJoinStatus, sizeof(g_lateJoinStatus), timerGetTicks());
            g_lateJoinPercent = static_cast<int>(100LL * incoming.download.in.offset / incoming.file.size);
        }
        return;
    }

    bool const saved = result == 1;
    if (saved)
    {
        rememberPack(incoming.file, incoming.download.in.path);
        LOG_F(INFO, "Received %s from game server (%d bytes)", incoming.file.name.c_str(), incoming.file.size);
    }
    else
        LOG_F(ERROR, "Could not verify and save %s", incoming.file.name.c_str());
    clearIncoming();
    sendReply(slot, id, saved ? FileSaved : FileRejected);
}

int waitForReply(void)
{
    auto const start = timerGetTicks();
    while (fileReply == -1 && mmulti_slotconnected(replySlot) && timerGetTicks() - start < idleTimeout)
    {
        Net_KeepWaitingPlayersAlive(replySlot);
        handleevents();
        Net_ParsePackets();
        G_PumpMatchDuringTransfer();   // the match goes on while a newcomer is answered
        if (fileReply == -1)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return fileReply;
}

bool sendFile(int slot, char const *path, ContentKind kind, int index, int total,
              uint32_t bundleCrc = 0, int bundleSize = 0)
{
    if (!mmulti_slotconnected(slot))
        return false;
    ContentFile file;
    file.kind = kind;
    file.name = basenameOf(path);
    if (!validName(file.name))
        return false;

    auto const fd = openContent(path);
    if (fd == buildvfs_kfd_invalid)
        return false;
    if (!identifyFile(fd, file))
    {
        kclose(fd);
        return false;
    }
    if (G_IsBaseGrp(file.crc, file.size))
    {
        LOG_F(ERROR, "%s is base game data; each player needs their own copy", path);
        kclose(fd);
        return false;
    }

    uint32_t const id = ++outgoingId;
    nnb_xferoffer_t offer = {};
    offer.id = id;
    offer.kind = static_cast<uint8_t>(kind);
    offer.size = file.size;
    offer.crc = file.crc;
    offer.index = static_cast<uint8_t>(index);
    offer.total = static_cast<uint8_t>(total);
    offer.bundleCrc = bundleCrc;
    offer.bundleSize = bundleSize;
    Bstrncpyz(offer.name, file.name.c_str(), sizeof(offer.name));
    uint8_t offerPacket[fileHeaderSize + NNB_XFER_NAME_MAX];
    replySlot = slot;
    fileReply = -1;
    mmulti_sendpacket(slot, offerPacket, NNB_XferPackOffer(PACKET_TYPE_FILE_HEADER, &offer, offerPacket));
    int const answer = waitForReply();
    bool ok = answer == HaveFile;

    if (answer == NeedFile)
    {
        LOG_F(INFO, "Sending %s (%d bytes) to player %d", file.name.c_str(), file.size, slot);
        unsigned char chunk[NNB_XFER_CHUNK_HEAD + chunkSize];
        fileReply = -1;
        ok = true;
        for (int offset = 0; offset < file.size;)
        {
            Net_KeepWaitingPlayersAlive(slot);
            int const count = min(chunkSize, file.size - offset);
            if (!Net_DrainReliableWindow(fileSendWindow) || fileReply == FileRejected || !mmulti_slotconnected(slot) ||
                kread(fd, chunk + 9, count) != count)
            {
                ok = false;
                break;
            }
            NNB_XferPackChunkHead(PACKET_TYPE_FILE_CHUNK, id, static_cast<uint32_t>(offset), chunk);
            mmulti_sendpacket(slot, chunk, NNB_XFER_CHUNK_HEAD + count);
            offset += count;
        }
        ok = ok && waitForReply() == FileSaved;
    }

    kclose(fd);
    replySlot = -1;
    if (!ok)
        LOG_F(WARNING, "Content transfer to player %d failed for %s", slot, file.name.c_str());
    return ok;
}

} // namespace

bool Net_ValidPackName(const char *name)
{
    return hasExtension(name, ".grp") || hasExtension(name, ".zip") ||
           hasExtension(name, ".pk3") || hasExtension(name, ".pk4") || hasExtension(name, ".ssi");
}

bool Net_ResolveContentPath(const char *name, std::string &path)
{
    char *where = nullptr;
    int const previousMode = pathsearchmode;
    pathsearchmode = 1;
    int const result = findfrompath(name, &where);
    pathsearchmode = previousMode;
    if (result != 0)
        return false;

    path = where;
    Xfree(where);
    std::replace(path.begin(), path.end(), '\\', '/');
    if (path[0] != '/' && (path.size() < 2 || path[1] != ':'))
    {
        char cwd[BMAX_PATH];
        if (!buildvfs_getcwd(cwd, sizeof(cwd)))
            return false;
        path = std::string(cwd) + "/" + path;
        std::replace(path.begin(), path.end(), '\\', '/');
    }
    if (path.size() >= BMAX_PATH || buildvfs_isdir(path.c_str()))
        return false;

    char full[BMAX_PATH];
    Bstrcpy(full, path.c_str());
    Bcorrectfilename(full + (full[1] == ':' ? 2 : 0), 0);
    path = full;
    return true;
}

bool Net_ResolvePack(const char *name, std::string &path)
{
    if (!Net_ValidPackName(name) || !validName(basenameOf(name)) || !Net_ResolveContentPath(name, path))
        return false;

    auto const fd = openContent(path.c_str());
    if (fd == buildvfs_kfd_invalid)
        return false;
    ContentFile file;
    file.kind = Pack;
    file.name = basenameOf(path.c_str());
    bool const ok = identifyFile(fd, file) && !G_IsBaseGrp(file.crc, file.size) && copyToCache(fd, file);
    kclose(fd);
    return ok && Net_ResolveContentPath(cachePath(file).c_str(), path);
}

bool Net_StageUserMap(const char *path, std::string &staged)
{
    auto assets = mapAssets(path, false);
    if (assets.empty())
        return false;

    uint32_t crc = 0;
    for (auto const &asset : assets)
    {
        unsigned char identity[8];
        B_BUF32(identity, asset.file.crc);
        B_BUF32(identity + 4, asset.file.size);
        crc = Bcrc32(asset.file.name.c_str(), asset.file.name.size() + 1, crc);
        crc = Bcrc32(identity, sizeof(identity), crc);
    }
    int const size = assets.front().file.size;
    for (auto &asset : assets)
    {
        asset.file.bundleCrc = crc;
        asset.file.bundleSize = size;
        auto const fd = openContent(asset.path.c_str());
        if (fd == buildvfs_kfd_invalid)
            return false;
        bool const copied = copyToCache(fd, asset.file);
        kclose(fd);
        if (!copied)
            return false;
    }
    staged = "/" + cachePath(assets.front().file);
    return true;
}

void Net_PollContent()
{
    auto &in = incoming.download.in;
    if (!in.stream)
        return;
    if (quitevent || !mmulti_slotconnected(connecthead))
    {
        clearIncoming();
        return;
    }

    bool const checking = in.catalogue;
    uint32_t const id = in.id;
    int const answer = incoming.download.poll();
    if (!checking)
        return; // Server chunks, not the repaint timer, reset the idle deadline.
    lastContentProgress = timerGetTicks();
    if (answer < 0 || answer == NeedFile)
    {
        int const percent = NNB_XferPercent(&in);
        char status[sizeof(g_lateJoinStatus)];
        if (NNB_XferProgress(&in, status, sizeof(status), lastContentProgress) && Bstrcmp(g_lateJoinStatus, status))
        {
            Bstrncpyz(g_lateJoinStatus, status, sizeof(g_lateJoinStatus));
            startwin_settitle(g_lateJoinStatus);
        }
        g_lateJoinPercent = percent;
    }
    else
    {
        if (answer == HaveFile)
            rememberPack(incoming.file, in.path);
        clearIncoming();
    }
    if (answer >= 0)
        sendReply(connecthead, id, static_cast<FileReply>(answer));
}

bool Net_HandleContentPacket(int slot, const char *packet, int length)
{
    bool const host = myconnectindex == connecthead;
    switch (packet[0])
    {
        case PACKET_TYPE_FILE_HEADER:
            if (!host && slot == connecthead)
                receiveOffer(slot, packet, length);
            break;
        case PACKET_TYPE_FILE_CHUNK:
            if (!host && slot == connecthead)
                receiveChunk(slot, packet, length);
            break;
        case PACKET_TYPE_FILE_REPLY:
        {
            // [type][id 4][reply 1]
            nnb_reader_t r = NNB_ReaderAt(packet, length, 1);
            uint32_t const id = NNB_Get32(&r);
            uint8_t const reply = NNB_Get8(&r);
            if (host && slot == replySlot && r.ok && !NNB_ReadLeft(&r) && id == outgoingId && reply <= FileRejected)
                fileReply = reply;
            break;
        }
        case PACKET_TYPE_CONTENT_READY:
        {
            // [type][protocol 1][base game CRC 4]; [type] alone keeps a waiting player waiting
            nnb_reader_t r = NNB_ReaderAt(packet, length, 1);
            uint8_t const protocol = NNB_Get8(&r);
            uint32_t const baseCrc = NNB_Get32(&r);
            if (!host && receivingStartup && r.ok && !NNB_ReadLeft(&r) && protocol == contentProtocol)
            {
                startupBaseCrc = static_cast<int32_t>(baseCrc);
                startupComplete = true;
            }
            break;
        }
        default:
            return false;
    }

    if (!host)
        lastContentProgress = timerGetTicks();
    return true;
}

static bool sendStartupPacks(int slot)
{
    for (int i = 0; i < g_netModFileCount; ++i)
        if (!sendFile(slot, g_netModFiles[i], Pack, i + 1, g_netModFileCount))
            return false;

    return true;
}

static void sendContentReady(int slot)
{
    uint8_t ready[6];
    nnb_writer_t w = NNB_Writer(ready, sizeof(ready));
    NNB_Put8(&w, PACKET_TYPE_CONTENT_READY);
    NNB_Put8(&w, contentProtocol);
    NNB_Put32(&w, g_selectedGrp ? g_selectedGrp->type->crcval : 0);
    mmulti_sendpacket(slot, ready, w.len);
}

void Net_KeepWaitingPlayersAlive(int activeSlot)
{
    auto const now = timerGetTicks();
    if (now - startupKeepalive < 3000)
        return;
    startupKeepalive = now;

    // Startup transfers run one peer at a time. The remaining peers may
    // already have handshaken and be waiting to receive their packs.
    uint8_t packet[1];
    nnb_writer_t w = NNB_Writer(packet, sizeof(packet));
    NNB_Put8(&w, PACKET_TYPE_CONTENT_READY);
    for (int slot = 1; slot < numplayers; ++slot)
        if (slot != activeSlot && mmulti_slotconnected(slot) && (sendingStartup || !g_player[slot].connected))
            mmulti_sendpacket(slot, packet, w.len);
}

bool Net_SendStartupContent(int slot)
{
    if (!sendStartupPacks(slot))
        return false;
    sendContentReady(slot);
    return true;
}

bool Net_ContentOnly(void)
{
    return sendingStartup;
}

bool Net_BootstrapContent(void)
{
    if (numplayers < 2)
        return true;
    if (myconnectindex == connecthead)
    {
        sendingStartup = true;
        for (int i = 1; i < numplayers; ++i)
        {
            if (!g_player[i].connected || nnbots::controls(i))
                continue;
            if (!sendStartupPacks(i))
            {
                mmulti_dropslot(i);
                g_player[i].connected = 0;
            }
        }
        sendingStartup = false;
        Net_RebuildConnectList();
        for (int i = 1; i < numplayers; ++i)
            if (g_player[i].connected && !nnbots::controls(i))
                sendContentReady(i);
        return true;
    }

    receivingStartup = true;
    lastContentProgress = timerGetTicks();
    char const *failure = nullptr;
    char packet[2048];
    int slot, length;
    while (!startupComplete && timerGetTicks() - lastContentProgress < idleTimeout)
    {
        handleevents();
        if (quitevent)
            break;
        Net_PollContent();
        if ((length = mmulti_getpacket_sized(&slot, reinterpret_cast<unsigned char *>(packet), sizeof(packet))) > 0 &&
            slot == connecthead)
            Net_HandleContentPacket(slot, packet, length);
        else if ((failure = mmulti_hostclosed(0, 1)) != nullptr)
            break;
        else
#ifdef __EMSCRIPTEN__
            nnb_webWait(8);
#else
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
#endif
    }
    receivingStartup = false;
    startwin_settitle(APPNAME);
    if (!startupComplete)
    {
        clearIncoming();
        if (quitevent)
            return false;
        if (failure || g_punchTargetAddr[0])
            Net_LaunchMenu(failure ? failure : "The server stopped responding during setup.");
        LOG_F(ERROR, "The server did not finish content negotiation. Check the connection and game version.");
        return false;
    }

    if (startupBaseCrc && (!g_selectedGrp || g_selectedGrp->type->crcval != startupBaseCrc))
    {
        auto const *const had = g_selectedGrp;
        g_selectedGrp = FindGroup(startupBaseCrc);
        if (!g_selectedGrp)
        {
            // Say which games, where both are known (Ion Fury and Ion Fury:
            // Aftershock both come as fury.grp).
            char const *theirs = nullptr;
            for (auto const *grp = listgrps; grp && !theirs; grp = grp->next)
                if (static_cast<uint32_t>(grp->crcval) == startupBaseCrc)
                    theirs = grp->name;
            char const *const mine = had && had->type ? had->type->name : nullptr;
            static char why[192];
            if (theirs && mine)
                Bsnprintf(why, sizeof(why), "The server plays %s; this game is %s.", theirs, mine);
            else if (theirs)
                Bsnprintf(why, sizeof(why), "The server plays %s, whose data this computer does not have.", theirs);
            else
                Bsnprintf(why, sizeof(why), "The server uses different base game data (GRP CRC %08x). Select the matching GRP.",
                          static_cast<unsigned>(startupBaseCrc));
            LOG_F(ERROR, "%s", why);
            if (g_punchTargetAddr[0])
                Net_LaunchMenu(why);   // joined from the menu or a web page: back there; does not return
            return false;
        }
    }

    if (!startupPacks.empty())
    {
        g_noAutoLoad = 1;
        clearScriptNamePtr();
        g_scriptNamePtr = nullptr;
        clearDefNamePtr();
        g_defNamePtr = nullptr;
    }
    G_ReplaceCommandGroups(startupPacks);
    return true;
}

bool Net_SendGameFiles(int slot)
{
    return Net_SendMap(boardfilename, slot);
}

bool Net_IsCachedMap(const char *map)
{
    unsigned crc;
    int size;
    return readMapKey(map, crc, size);
}

bool Net_SendMap(const char *map, int slot)
{
    if (myconnectindex != connecthead || !map[0])
        return true;
    // A level of the game named with --game.levels: every player has it.
    if (!Net_IsCachedMap(map) && G_CrossplayLevel(map))
        return true;

    unsigned bundle;
    int size;
    if (!readMapKey(map, bundle, size))
        return false;
    auto const assets = mapAssets(map, true);
    if (assets.empty())
        return false;
    for (int i = 1; i < numplayers; ++i)
    {
        if (nnbots::controls(i) || !(slot < 0 ? g_player[i].connected : slot == i))
            continue;
        for (size_t index = 0; index < assets.size(); ++index)
        {
            if (!sendFile(i, assets[index].path.c_str(), UserMap, index + 1, assets.size(), bundle, size))
                return false;
        }
    }
    return true;
}

bool Net_SendLooseFile(const char *path)
{
    if (myconnectindex != connecthead || numplayers < 2)
        return false;
    for (int i = 1; i < numplayers; ++i)
        if (g_player[i].connected && !nnbots::controls(i) && !sendFile(i, path, LooseFile, 1, 1))
            return false;
    return true;
}

bool Net_FileProgress(char *out, size_t capacity)
{
    return NNB_XferProgress(&incoming.download.in, out, capacity, timerGetTicks());
}
