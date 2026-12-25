#pragma once

// Duke and Redneck expose one-based map numbers. Check the original values
// before subtracting or narrowing them. A level just past the last entry
// would otherwise select the first map in the next episode.
static inline bool NNB_ParseChangeLevel(osdcmdptr_t parm, bool singleVolume, int volumeCount,
                                        int &volume, int &level)
{
    if (parm->numparms != (singleVolume ? 1 : 2))
        return false;

    char *end;
    long const episode = singleVolume ? 1 : Bstrtol(parm->parms[0], &end, 10);
    if ((!singleVolume && (*end || episode > volumeCount)) || episode < 1 || episode > MAXVOLUMES)
        return false;
    long const number = Bstrtol(parm->parms[parm->numparms - 1], &end, 10);
    if (*end || number < 1 || number > MAXLEVELS)
        return false;

    volume = (int)episode - 1;
    level = (int)number - 1;
    return true;
}
