#pragma once

#include "gamedef.h"
#include "global.h"

// The compiler releases its name hash after parsing. Look up the active CON
// definition, including any later override, without retaining a script pointer.
static inline int C_FindLabelId(char const *name, int type)
{
    if (label && labeltype)
        for (int id = g_labelCnt - 1; id >= 0; --id)
            if ((labeltype[id] & type) && !Bstrcmp(label + (id << 6), name))
                return id;
    return -1;
}

static inline int32_t C_DefineValue(char const *name, int32_t fallback, int *found = nullptr)
{
    int const id = labelcode ? C_FindLabelId(name, LABEL_DEFINE) : -1;
    if (found) *found = id >= 0;
    return id >= 0 ? labelcode[id] : fallback;
}

// Duke64 defines a short-lived actor attached to its missile launcher
// shots. Only use that behaviour for scripts with the launcher and light.
static inline int C_MissileLightTile()
{
    static int labelsSeen = -1, tile = -1;
    if (labelsSeen != g_labelCnt)
    {
        labelsSeen = g_labelCnt;
        tile = C_DefineValue("MISSILELIGHT", -1);
        if (tile <= 0 || tile >= MAXTILES || C_DefineValue("MISSILELAUNCHER", -1) <= 0)
            tile = -1;
    }
    return tile;
}
