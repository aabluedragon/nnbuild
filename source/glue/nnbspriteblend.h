#pragma once

#include <stdint.h>

enum
{
    NNB_AHEAD_EASE_MS = 120,
    NNB_AHEAD_LEAP = 24,   // ignore small differences, including ordinary acceleration
};

struct nnb_spriteoffset_t
{
    int32_t x, y, z;
    double start;
};

// The previous velocity comes from pictures that already include the old
// correction. Compare it to today's picture including the remaining offset.
// On a new path replace that offset with the full difference exactly once.
static inline bool NNB_SpriteBlend(nnb_spriteoffset_t &offset, double now, bool revised,
                                   int32_t &dx, int32_t &dy, int32_t &dz)
{
    double const age = now - offset.start;
    double left = age >= 0 && age < NNB_AHEAD_EASE_MS ? 1.0 - age / NNB_AHEAD_EASE_MS : 0;
    left = left * left * (3.0 - 2.0 * left);
    int32_t const x = (int32_t)(offset.x * left), y = (int32_t)(offset.y * left), z = (int32_t)(offset.z * left);
    if (revised)
    {
        int64_t const rx = (int64_t)dx - x, ry = (int64_t)dy - y, rz = ((int64_t)dz - z) / 16;
        // A teleport or a different sprite occupying this slot starts fresh.
        if (rx <= -4096 || rx >= 4096 || ry <= -4096 || ry >= 4096 || rz <= -4096 || rz >= 4096
            || rx*rx + ry*ry + rz*rz >= 4096LL * 4096)
        {
            offset = {};
            dx = dy = dz = 0;
            return false;
        }
        if (rx*rx + ry*ry + rz*rz > NNB_AHEAD_LEAP * NNB_AHEAD_LEAP)
        {
            offset = {dx, dy, dz, now};
            return true;
        }
    }
    dx = x;
    dy = y;
    dz = z;
    return false;
}
