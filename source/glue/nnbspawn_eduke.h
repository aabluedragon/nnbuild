#pragma once

#include "nnbspawn.h"

static inline int NNB_UnoccupiedSpawn(int player, int first, int count)
{
    return NNB_FindSpawn(first, count, [&](int index)
    {
        auto const &point = g_playerSpawnPoints[index].pos;
        for (int PLAYING_PLAYERS(i))
        {
            auto const other = g_player[i].ps;
            if (i != player && other && (unsigned)other->i < MAXSPRITES && sprite[other->i].extra > 0 &&
                FindDistance2D(other->pos.x - point.x, other->pos.y - point.y) < 1024)
                return false;
        }
        return true;
    });
}
