#pragma once

#include "nnbspawn.h"

// Spawn and idle use exactly the same animation, including on a late join
// where the map clock is already past the idle voice threshold. Track the
// cause locally so suppressing the startup cue changes no simulation timers.
inline bool &NNB_SpawnGesture(int player)
{
    static bool spawning[MAXPLAYERS];
    return spawning[player];
}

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
