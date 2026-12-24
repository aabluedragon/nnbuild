// File order and progress totals for a map change or a new connection.
#pragma once
#include "netshared.h"
#include "nnbmapmusic.h"

struct nnb_mapfiles_t
{
    char track[BMAX_PATH];
    char const *path[NNB_MAX_NETFILES + 2];
    int count = 0;

    nnb_mapfiles_t(char const *map, nnb_netfiles_t const *extras = nullptr)
    {
        if (extras)
            for (int i = 0; i < extras->count; ++i)
                path[count++] = extras->path[i];
        if (!map || !*map)
            return;
        add(map);
        if (NNB_FindMapMusic(track, map))
            add(track);
    }

private:
    void add(char const *file)
    {
        for (int i = 0; i < count; ++i)
            if (!Bstrcasecmp(NNB_XferBaseName(path[i]), NNB_XferBaseName(file)))
                return;
        path[count++] = file;
    }
};
