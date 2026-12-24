#pragma once

// Attach a render-only indicator to the interpolated body. Appending a
// tsprite keeps it out of collision, game logic and network snapshots.
#include "build.h"

// Twelve world units for the visible height. Build scales each vertical
// pixel by yrepeat * 4 in z coordinates (256 per unit).
static inline int NNB_IconRepeat(int tile, int limit = 64)
{
    if ((unsigned)tile >= MAXTILES || tilesiz[tile].y <= 0)
        return 0;
    return clamp((12 * 64) / (int)tilesiz[tile].y, 2, limit);
}

static inline void NNB_AddOverheadIcon(tspritetype const &body, int tile, int rise, int repeat,
                                       int palette, bool rotate, int stat)
{
    if (spritesortcnt >= maxspritesonscreen || (unsigned)tile >= MAXTILES || !tilesiz[tile].y)
        return;

    auto &icon = tsprite[spritesortcnt++];
    icon = body;
    icon.statnum = stat;
    icon.cstat = rotate ? CSTAT_SPRITE_ALIGNMENT_WALL : 0;
    icon.ang = ((int(totalclock) & 255) << 3);
    icon.picnum = tile;
    icon.z -= rise;
    icon.xoffset = icon.yoffset = 0;
    icon.xrepeat = icon.yrepeat = repeat;
    icon.shade = -12;
    icon.pal = palette;
}
