#pragma once

#include <string>

namespace nnbjs
{
// Keep the launcher, script loader and multiplayer transfer policy in sync.
inline bool isSource(std::string const &name)
{
    auto const dot = name.rfind('.');
    if (dot == std::string::npos) return false;
    auto ext = name.substr(dot);
    for (char &c : ext)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return ext == ".js" || ext == ".ts" || ext == ".mjs" || ext == ".cjs" || ext == ".mts" || ext == ".cts";
}
}
