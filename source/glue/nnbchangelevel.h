#pragma once

// Duke and Redneck expose one-based map numbers. Check the original values
// before subtracting or narrowing them. A level just past the last entry
// would otherwise select the first map in the next episode.
static inline bool NNB_ParseChangeLevel(osdcmdptr_t parm, bool singleVolume, int volumeCount,
                                        int &volume, int &level)
{
    // Keep the shareware shorthand, but accept the same episode/level
    // command an operator would use for that map in the registered game.
    char *end;
    long episode = 1;
    if (parm->numparms == 2)
    {
        episode = Bstrtol(parm->parms[0], &end, 10);
        if (*end || episode < 1 || episode > MAXVOLUMES || episode > (singleVolume ? 1 : volumeCount))
            return false;
    }
    else if (!singleVolume || parm->numparms != 1)
        return false;
    long const number = Bstrtol(parm->parms[parm->numparms - 1], &end, 10);
    if (*end || number < 1 || number > MAXLEVELS)
        return false;

    volume = (int)episode - 1;
    level = (int)number - 1;
    return true;
}
