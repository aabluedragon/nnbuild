// Use the same search order for playback, file offers and map changes.
// Group-backed levels (e.g. LEV1.MAP) may include their track in the group.
#pragma once

static inline bool NNB_FindMapMusic(char (&out)[BMAX_PATH], char const *map)
{
    if (!map || !*map || Bstrlen(map) >= sizeof(out))
        return false;
    Bstrcpy(out, map);
    Bcorrectfilename(out, 0);
    char *dot = Bstrrchr(out, '.');
    char const *slash = Bstrrchr(out, '/');
    if (!dot || (slash && dot < slash))
        dot = out + Bstrlen(out);
    static char const *const exts[] = {
#ifdef HAVE_FLAC
        ".flac", ".FLAC",
#endif
#ifdef HAVE_VORBIS
        ".ogg", ".OGG",
#endif
        ".mid", ".MID"
    };
    for (auto ext : exts)
    {
        if (dot - out + Bstrlen(ext) >= sizeof(out))
            continue;
        Bstrcpy(dot, ext);
        auto const file = kopen4loadfrommod(out, 0);
        if (file != buildvfs_kfd_invalid)
        {
            kclose(file);
            return true;
        }
    }
    out[0] = 0;
    return false;
}
