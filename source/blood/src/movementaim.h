#pragma once

#include <stdint.h>

// Blood sends forward and strafe relative to the player's heading. Host
// packets replace predicted turns in the input FIFO and can move a whole
// turn into a later row. Keep the original samples alongside the FIFO.
struct BloodMovementAim
{
    uint32_t sampled[256]{}, pending[256]{};
    int32_t first = 0, end = 0;

    void record(int32_t tick, int32_t turn)
    {
        sampled[tick & 255] = (uint32_t)turn;
    }

    // Work back from the same endpoint the camera will use. Undo each
    // simulated turn and its corresponding local sample to recover the
    // difference at the start of that tick. Unsigned arithmetic keeps
    // full turns and crossings of angle zero well defined.
    template <typename Read>
    void prepare(int32_t from, int32_t to, int32_t remaining, Read simulated)
    {
        first = from;
        end = to;
        if (from < 0 || from >= to || (int64_t)to - from > 256)
        {
            end = first;
            return;
        }
        uint32_t gap = (uint32_t)remaining;
        for (int32_t t = to; t > from; )
        {
            --t;
            gap += (uint32_t)simulated(t) - sampled[t & 255];
            pending[t & 255] = gap;
        }
    }

    int32_t heading(int32_t tick, int32_t predicted) const
    {
        if (tick < first || tick >= end)
            return predicted;
        return ((uint32_t)predicted + pending[tick & 255]) & ((2048u << 16) - 1);
    }
};
