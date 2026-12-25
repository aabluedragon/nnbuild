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

    // Both mmulti games identify the level after its files. Use the
    // exact name, size and checksum of the offer sent to this peer.
    nnb_xferoffer_t send(nnb_sendfn fn, void *peer, uint8_t header, uint8_t chunk, char const *game) const
    {
        nnb_xferoffer_t map{};
        for (int i = 0; i < count; ++i)
            NNB_SendFile(fn, peer, path[i], i + 1, count, header, chunk, game, i == selected ? &map : nullptr);
        return map;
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
