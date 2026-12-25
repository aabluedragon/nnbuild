#pragma once

#include "compat.h"
#include "osd.h"

// bind <key/button> [norepeat] <command> [arguments...]. Keep all words,
// including the height and depth when binding a video mode change.
template <size_t N>
static inline bool OSD_BindCommand(osdcmdptr_t args, char (&text)[N], int &repeat)
{
    if (args->numparms < 2)
        return false;
    repeat = Bstrcasecmp(args->parms[1], "norepeat") != 0;
    size_t used = 0;
    for (int i = repeat ? 1 : 2; i < args->numparms; ++i)
    {
        const size_t length = Bstrlen(args->parms[i]);
        if (length + (used != 0) >= N - used)
            return false;
        if (used)
            text[used++] = ' ';
        Bmemcpy(text + used, args->parms[i], length);
        used += length;
    }
    text[used] = 0;
    return used != 0;
}
