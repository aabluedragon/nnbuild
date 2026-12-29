// File order and progress totals for a map change or a new connection.
#pragma once
#include "netshared.h"
#include "nnbmapmusic.h"

struct nnb_mapfiles_t
{
    char track[BMAX_PATH];
    char const *path[NNB_MAX_NETFILES + 2];
    int count = 0;
    int selected = -1;

    nnb_mapfiles_t(char const *map, nnb_netfiles_t const *extras = nullptr, bool includeMusic = true)
    {
        if (extras)
            for (int i = 0; i < extras->count; ++i)
                path[count++] = extras->path[i];
        if (!map || !*map)
            return;
        selected = add(map);
        // A joiner gets a flat directory. If an extra file has the same
        // name, the host's selected map must be the one that arrives.
        path[selected] = map;
        if (includeMusic && NNB_FindMapMusic(track, map))
            add(track);
    }

private:
    int add(char const *file)
    {
        for (int i = 0; i < count; ++i)
            if (!Bstrcasecmp(NNB_XferBaseName(path[i]), NNB_XferBaseName(file)))
                return i;
        path[count] = file;
        return count++;
    }
};

// One independent transfer per joining peer. Do not pause a running game or
// keep a file open while a player looks in the catalogue. The join continues
// on the last answer, after the player has verified and mounted the files.
struct nnb_filebatch_t
{
    nnb_xferoffer_t map{};
    bool pending = false;
    int level = 0;

    // A level change on the same connection can replace the queued map
    // without restarting a mod that the client is already downloading.
    bool replaceQueuedMap(nnb_mapfiles_t const &files)
    {
        if (!pending || failed || index >= (size_t)files.count ||
            (selected >= 0 && (int)index >= selected) ||
            (files.selected >= 0 && (int)index >= files.selected))
            return false;
        for (size_t i = 0; i <= index; ++i)
            if (paths[i] != files.path[i])
                return false;
        setFiles(files);
        return true;
    }

    // True when there is nothing left to wait for (including a legacy push).
    bool begin(nnb_mapfiles_t const &files, nnb_sendfn sendFn, void *peer, uint8_t headerType,
               uint8_t chunkType, char const *tag, bool negotiated, int mapLevel = 0)
    {
        setFiles(files);
        send = sendFn;
        ctx = peer;
        header = headerType;
        chunk = chunkType;
        game = tag;
        level = mapLevel;
        index = 0;
        pending = failed = false;
        return next(negotiated);
    }

    // A connected peer can keep acknowledging ENet traffic without ever
    // answering an offer. Bound each step, not the combined size of a mod.
    bool expired(uint32_t now)
    {
        if (pending && !failed && now - started > (sending ? 120000u : 30000u))
        {
            LOG_F(WARNING, "%s: no file reply for %s", game, offer.name);
            failed = true;
        }
        return pending && failed;
    }

    bool reply(uint8_t const *data, int len)
    {
        if (!pending || failed || len != 6 || data[0] != header || B_UNBUF32(data+1) != offer.id)
            return false;
        uint8_t const answer = data[5];
        if (!sending && answer == NNB_XFER_NEED)
        {
            sending = true;
            auto const fil = kopen4loadfrommod(paths[index].c_str(), 0);
            bool const sent = fil != buildvfs_kfd_invalid && kfilelength(fil) == offer.size &&
                              NNB_SendChunks(send, ctx, fil, offer, chunk, game);
            if (fil != buildvfs_kfd_invalid)
                kclose(fil);
            started = timerGetTicks();
            if (!sent)
            {
                LOG_F(ERROR, "%s: could not read offered file %s", game, offer.name);
                failed = true;
            }
            return false;
        }
        if (answer == NNB_XFER_REJECTED)
        {
            LOG_F(WARNING, "%s: joiner could not use %s", game, offer.name);
            failed = true;
            return false;
        }
        if (answer != (sending ? NNB_XFER_SAVED : NNB_XFER_HAVE))
            return false;
        ++index;
        return next(true);
    }

private:
    std::vector<std::string> paths;
    nnb_sendfn send = nullptr;
    void *ctx = nullptr;
    char const *game = nullptr;
    int selected = -1;
    size_t index = 0;
    uint8_t header = 0, chunk = 0;
    bool sending = false, failed = false;
    uint32_t started = 0;
    nnb_xferoffer_t offer{};

    void setFiles(nnb_mapfiles_t const &files)
    {
        paths.clear();
        for (int i = 0; i < files.count; ++i)
            paths.emplace_back(files.path[i]);
        selected = files.selected;
        map = {};
    }

    bool next(bool ask)
    {
        sending = false;
        for (; index < paths.size(); ++index)
        {
            if (!NNB_SendFile(send, ctx, paths[index].c_str(), (int)index + 1, (int)paths.size(),
                              header, chunk, game, &offer, ask))
                continue;
            if ((int)index == selected)
                map = offer;
            if (ask)
            {
                pending = true;
                started = timerGetTicks();
                return false;
            }
        }
        paths.clear();
        pending = false;
        return true;
    }
};
