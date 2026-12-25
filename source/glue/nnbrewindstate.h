// A client that jumps over several ticks never recorded the player positions
// at the start of those ticks. The next shot can still refer to one of them.
// Carry only the reachable part of each walk in an optional snapshot section.
// Ordinary same-tick loads and rewinds keep the client's existing history.
#pragma once

#include "nnbpacket.h"
#include "nnbrewind.h"
#include "nnbstate.h"

enum
{
    // PowerSlave can resolve a shot two ticks after the trigger.
    NNB_REWIND_WINDOW = NNB_REWIND_MAX + 2,
    // One count per slot, one width byte and at most four words per sample.
    NNB_REWIND_BYTES = NNB_REWIND_PLAYERS * (1 + NNB_REWIND_WINDOW * 17),
};
static_assert(NNB_REWIND_WINDOW <= (int)NNB_REWIND_TICKS, "rewind window exceeds the position ring");

// Work backwards from the last position. Constant velocity needs no
// coordinate bytes after the first two samples. Unsigned arithmetic keeps
// the prediction and its residual exact even at the signed coordinate limits.
static inline void NNB_RewindWriteHistory(nnb_statewriter_t *state, nnb_rewind_t const &rw, int32_t next)
{
    uint8_t bytes[NNB_REWIND_BYTES];
    auto w = NNB_Writer(bytes, sizeof(bytes));
    for (auto const &player : rw.at)
    {
        int const start = w.len;
        NNB_Put8(&w, 0);
        uint32_t last[4] = {}, step[4] = {};
        int32_t since = 0;
        for (int i = 0; i < NNB_REWIND_WINDOW && next > i; ++i)
        {
            int32_t const tick = next - 1 - i;
            auto const &at = player[tick & (NNB_REWIND_TICKS - 1)];
            if (tick < since || at.tick != tick || !at.ok)
                break;
            since = at.since;
            ++bytes[start];
            uint32_t const pos[] = { (uint32_t)at.x, (uint32_t)at.y, (uint32_t)at.z, (uint32_t)at.sect };
            int const widths = w.len;
            NNB_Put8(&w, 0);
            for (int k = 0; k < 4; ++k)
            {
                uint32_t const diff = pos[k] - last[k];
                int32_t const v = (int32_t)(diff - step[k]);
                last[k] = pos[k];
                step[k] = i ? diff : 0;
                if (!v)
                    continue;
                int const code = v == (int8_t)v ? 1 : v == (int16_t)v ? 2 : 3;
                bytes[widths] |= (uint8_t)(code << (2 * k));
                if (code == 1) NNB_Put8(&w, v);
                else if (code == 2) NNB_Put16(&w, v);
                else NNB_Put32(&w, v);
            }
        }
    }
    NNB_StateAdd(state, "RPOS", bytes, w.len);
}

static inline bool NNB_RewindReadHistory(nnb_state_t const *state, nnb_rewind_t &rw, int32_t next, int sectors)
{
    int32_t size = 0;
    auto const data = NNB_StateFind(state, "RPOS", &size);
    if (!data || next <= 0 || sectors <= 0 || size < NNB_REWIND_PLAYERS || size > NNB_REWIND_BYTES)
        return false;
    auto r = NNB_Reader(data, size);
    nnb_rewind_t history;
    NNB_RewindReset(&history);
    history.now = next - 1;
    for (auto &player : history.at)
    {
        int const count = NNB_Get8(&r);
        if (count > NNB_REWIND_WINDOW || count > next)
            return false;
        uint32_t pos[4] = {}, step[4] = {};
        for (int i = 0; i < count; ++i)
        {
            unsigned const widths = NNB_Get8(&r);
            for (int k = 0; k < 4; ++k)
            {
                unsigned const code = (widths >> (2 * k)) & 3;
                int32_t const v = code == 0 ? 0 : code == 1 ? (int8_t)NNB_Get8(&r)
                                : code == 2 ? (int16_t)NNB_Get16(&r) : (int32_t)NNB_Get32(&r);
                uint32_t const diff = step[k] + v;
                pos[k] += diff;
                step[k] = i ? diff : 0;
            }
            if (!r.ok || pos[3] >= (unsigned)sectors)
                return false;
            int32_t const tick = next - 1 - i;
            player[tick & (NNB_REWIND_TICKS - 1)] = {
                tick, (int32_t)pos[0], (int32_t)pos[1], (int32_t)pos[2], (int32_t)pos[3], 1, next - count
            };
        }
    }
    if (!r.ok || NNB_ReadLeft(&r))
        return false;
    rw = history;
    return true;
}
