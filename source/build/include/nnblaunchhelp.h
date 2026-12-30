#pragma once

#include "compat.h"

// The startup layer needs to skip the setup/log window before the launcher
// runs. Keep the decision identical there and in the game dispatcher.
enum class NNBHelp { Inactive, Text, Window };

inline NNBHelp NNB_RequestedHelp(int argc, char const *const *argv)
{
#ifndef __EMSCRIPTEN__
    for (int i = 1; i < argc; ++i)
    {
        char const *arg = argv[i];
        if (!arg || *arg != '-') continue;
        if (!Bstrcasecmp(arg, "-net") || !Bstrcasecmp(arg, "--net") ||
            !Bstrcasecmp(arg, "--editor-mcp") || !Bstrcmp(arg, "--"))
            break;
        // A player name or console command can itself look like an option.
        char const *key = arg + (arg[1] == '-' ? 2 : 1);
        if (!Bstrcasecmp(key, "name") || !Bstrcasecmp(key, "pname") ||
            !Bstrcasecmp(key, "cmd") || !Bstrcasecmp(key, "password") ||
            !Bstrcasecmp(key, "servername") || !Bstrcmp(arg, "-c"))
        {
            ++i;
            continue;
        }
        if (!Bstrcasecmp(key, "help") || !Bstrcmp(key, "?"))
            return NNBHelp::Text;
        // -hFILE and -h FILE are also legacy definitions-file switches.
        if (!Bstrcasecmp(arg, "-h") && (i + 1 == argc || argv[i+1][0] == '-'))
            return NNBHelp::Window;
    }
#else
    (void)argc;
    (void)argv;
#endif
    return NNBHelp::Inactive;
}

void NNB_ShowLaunchHelp(NNBHelp mode);
