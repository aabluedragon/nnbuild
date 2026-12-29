// One incoming file. Keep HTTP out of the game simulation: the regular
// join / network pump polls it while the game can still draw and process input.
#pragma once
#include "nnbxfer.h"
#include "nnbaddons.h"
#include "nnbloadui.h"
#include "timer.h"
#include "log.h"

// Keep network content out of the player's working files, including on a
// first join. A different version of the same map gets a different folder.
static inline std::string NNB_CacheDirectory(uint32_t crc, int32_t size, bool create = false)
{
    char directory[64];
    Bsnprintf(directory, sizeof(directory), "netcache/%08x-%d", crc, size);
    if (create)
    {
        buildvfs_mkdir("netcache", 0700);
        buildvfs_mkdir(directory, 0700);
    }
    return directory;
}

struct nnb_download_t
{
    nnb_xferin_t in{};
    nnb_addon_t *lookup = nullptr;
    uint32_t reported = 0;

    void clear()
    {
        NNB_AddonFree(lookup);
        lookup = nullptr;
        NNB_XferInClear(&in);
    }

    bool begin(nnb_xferoffer_t const &offer, char const *path, char const *game, bool bloodMap = false)
    {
        clear();
        reported = timerGetTicks();
        if (!NNB_XferInBegin(&in, &offer, path, reported, NNB_DownloadMeter, true))
            return false;
        LOG_F(INFO, "Checking NukemNet for %s (%d bytes, file %u of %u)", offer.name, offer.size,
              (unsigned)offer.index, (unsigned)offer.total);
        // Old Blood hosts cannot identify a revision of a checksummed map.
        // If that identity is missing, use the authoritative pushed copy.
        nnb_addoncheck_t const checkMap = [](void const *ctx, uint8_t const *data, size_t size) {
            auto const &file = *static_cast<nnb_xferin_t const *>(ctx);
            return file.checkMap && size > 4 && Bcrc32(data, size - 4, 0) == file.mapCrc;
        };
        lookup = NNB_AddonStart(game, offer.name, offer.size, offer.crc, reported,
                                bloodMap ? checkMap : nullptr, &in);
        return true;
    }

    // Return the reply for this offer, or -1 if pending. The game server
    // has sent no data yet while a negotiated offer is in the catalogue.
    int poll()
    {
        if (!in.stream)
            return -1;
        uint32_t const now = timerGetTicks();
        if (!in.catalogue)
        {
            // A slow first chunk still needs a visible startup window.
            if (now - reported >= 500)
            {
                reported = now;
                NNB_XferReport(&in);
            }
            return -1;
        }
        nnb_addonprogress_t p{};
        std::vector<uint8_t> data;
        int const result = NNB_AddonPoll(lookup, now, p, data);
        char const *name = NNB_XferBaseName(in.path);
        if (!result)
        {
            bool const started = p.total && (in.started != p.started || in.archiveSize != p.total);
            if (started)
                LOG_F(INFO, "Downloading %s from NukemNet (%d bytes)", name, p.total);
            if (started || in.received != p.done || now - reported > 500)
            {
                in.started = p.started;
                in.received = p.done;
                in.archiveSize = p.total;
                reported = now;
                NNB_XferReport(&in);
            }
            return -1;
        }

        NNB_AddonFree(lookup);
        lookup = nullptr;
        if (result > 0)
        {
            in.received = in.archiveSize = p.total;
            if (NNB_XferInWrite(&in, 0, data.data(), (int)data.size()) != 1)
                return NNB_XFER_REJECTED;
            LOG_F(INFO, "Received %s from NukemNet", NNB_XferBaseName(in.path));
            return NNB_XFER_HAVE;
        }

        // No catalogue data has entered the temporary file. Restart the
        // meter at zero using the uncompressed size and the new source.
        in.catalogue = false;
        reported = in.started = now;
        NNB_XferReport(&in);
        LOG_F(INFO, "Downloading %s from game server (%d bytes)", name, in.size);
        return NNB_XFER_NEED;
    }
};
