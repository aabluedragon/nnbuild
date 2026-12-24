#pragma once

// Keep the game's chosen start whenever possible. A late join or a respawn
// can otherwise place two players at the same coordinates. Search at most
// once around the list, without advancing the simulation's random stream.
// On crowded maps with no free starts use the game's usual fallback.
template <typename Available>
static inline int NNB_FindSpawn(int first, int count, Available available)
{
    for (int n = 0; n < count; ++n)
    {
        int const index = (first + n) % count;
        if (available(index))
            return index;
    }
    return first;
}
