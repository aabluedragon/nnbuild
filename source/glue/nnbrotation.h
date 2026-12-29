#pragma once

// The games without Duke's mapcycle use the same local maplist.txt as
// the Vienna vote scripts. Never turn its contents into console commands.
#include "compat.h"
#include "vfs.h"

namespace nnbround
{
struct Map
{
    int episode = 0, level = 0; // E1L1 is 1,1
    char file[BMAX_PATH] = {};
};

inline char const *baseName(char const *path)
{
    char const *base = path;
    for (; *path; ++path)
        if (*path == '/' || *path == '\\') base = path + 1;
    return base;
}

// Take the next usable entry after the running map, wrapping to the first
// if necessary. Accept optional titles after a level code (PowerSlave).
template<typename Available>
inline Map nextMap(int episode, int level, char const *file, Available available)
{
    auto const list = kopen4load("maplist.txt", 0);
    if (list == buildvfs_kfd_invalid) return {};
    char text[16384];
    int const n = kread(list, text, sizeof(text)-1);
    kclose(list);
    if (n <= 0) return {};
    text[n] = 0;
    Map first;
    bool found = false;
    for (char *line = text; line; )
    {
        char *token = line + strspn(line, " \t");
        line = strchr(line, '\n');
        if (line) *line++ = 0;
        token[strcspn(token, " \t\r#")] = 0;
        size_t const len = Bstrlen(token);
        if (!len || len >= BMAX_PATH || token[0] == ';' || !Bstrncmp(token, "//", 2)) continue;
        Map candidate;
        int end = 0;
        bool const code = sscanf(token, "%*[Ee]%3d%*[Ll]%3d%n", &candidate.episode, &candidate.level, &end) == 2 &&
                          end == int(len) && candidate.episode > 0 && candidate.level > 0;
        if (!code)
        {
            if (len <= 4 || Bstrcasecmp(token+len-4, ".map")) continue;
            candidate = {};
            Bstrcpy(candidate.file, token);
        }
        bool const current = code ? (!file || !*file) && candidate.episode == episode && candidate.level == level :
                                    file && !Bstrcasecmp(baseName(candidate.file), baseName(file));
        if (current) found = true;
        if (!available(candidate)) continue;
        if (!first.level && !first.file[0]) first = candidate;
        if (found && !current) return candidate;
    }
    return first;
}
}
