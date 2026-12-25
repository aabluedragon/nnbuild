#pragma once

#include <stdint.h>
#include <string.h>
#ifdef _MSC_VER
# include <intrin.h>
#endif

// The classic renderer clips each sprite against the saved wall spans in
// reverse order. Index the endpoints and nearest depth once per mask pass.
// Buckets may include extra walls. The caller still tests the original
// pixel boundaries, depth and clipping rules in the same order.
template <int MaxWalls> class SmostIndex
{
    static constexpr int Columns = 64;
    static constexpr int Groups = (MaxWalls + 31) / 32;
    uint32_t starts[Columns][Groups], ends[Columns][Groups], depths[Columns][Groups];
    int step = 0, count = 0;

    static int depth(int y)
    {
        // Saturate at either end. A masked wall without a depth test
        // requests the last bucket, which includes all depths.
        int const d = y > 0 ? y >> 15 : 0;
        return d < Columns ? d : Columns - 1;
    }

    int column(int x) const
    {
        int const c = x / step;
        return c < 0 ? 0 : c < Columns ? c : Columns - 1;
    }

public:
    void build(int width, int draws, int n, int32_t const *walls, int32_t const *left, int32_t const *right,
               int32_t const *near1, int32_t const *near2)
    {
        count = n;
        step = 0;
        if (width <= 0 || draws < 32 || n < 64 || n > MaxWalls)
            return;

        step = (width + Columns - 1) / Columns;
        int const groups = (n + 31) / 32;
        for (int c = 0; c < Columns; ++c)
        {
            memset(starts[c], 0, groups * sizeof(uint32_t));
            memset(depths[c], 0, groups * sizeof(uint32_t));
            memset(ends[c], 0, groups * sizeof(uint32_t));
        }
        for (int i = 0; i < n; ++i)
        {
            uint32_t const bit = uint32_t(1) << (i & 31);
            int const j = walls[i];
            depths[depth(near1[j] < near2[j] ? near1[j] : near2[j])][i >> 5] |= bit;
            starts[column(left[j])][i >> 5] |= bit;
            ends[column(right[j])][i >> 5] |= bit;
        }
        // starts[c] now includes spans starting anywhere up to column c,
        // ends[c] all spans ending at or beyond column c, and depths[c]
        // spans with at least one endpoint in bucket c or closer.
        for (int c = 1; c < Columns; ++c)
            for (int g = 0; g < groups; ++g)
            {
                depths[c][g] |= depths[c - 1][g];
                starts[c][g] |= starts[c - 1][g];
                ends[Columns - 1 - c][g] |= ends[Columns - c][g];
            }
    }

    struct Scan
    {
        uint32_t const *first, *last, *front;
        int remaining;
        uint32_t mask;

        int next()
        {
            if (!first)
                return --remaining;
            while (!mask)
            {
                if (!remaining) return -1;
                --remaining;
                mask = first[remaining] & last[remaining] & front[remaining];
            }
#ifdef _MSC_VER
            unsigned long bit;
            _BitScanReverse(&bit, mask);
#else
            int const bit = 31 - __builtin_clz(mask);
#endif
            mask ^= uint32_t(1) << bit;
            return remaining * 32 + bit;
        }
    };

    Scan overlap(int x1, int x2, int y = INT32_MAX) const
    {
        if (!step)
            return {nullptr, nullptr, nullptr, count, 0};
        return {starts[column(x2)], ends[column(x1)], depths[depth(y)], (count + 31) / 32, 0};
    }
};

// Saved coordinates are 16-bit. Some sprite paths use 32-bit accumulators,
// so compare at the destination width. Constant-size groups let the compiler
// use vector min/max without assuming that either buffer is aligned.
template<bool Upper, typename T>
static inline void clipSavedSpan(T *__restrict dst, int16_t const *__restrict saved, int count)
{
    int x = 0;
    for (; x + 8 <= count; x += 8)
        for (int j = x; j < x + 8; ++j)
        {
            T const a = dst[j], b = saved[j];
            dst[j] = (Upper ? b > a : b < a) ? b : a;
        }
    for (; x < count; ++x)
    {
        T const a = dst[x], b = saved[x];
        dst[x] = (Upper ? b > a : b < a) ? b : a;
    }
}
