#pragma once

#include <stdint.h>

// Queue measured work for the next video page. Downloads can span normal
// game frames while the server is still running the preceding map.
// During a web join, the browser overlay covers the in-game title. Pass
// that title separately to identify the destination above the same meter.
void NNB_LevelProgress(char const *name, int32_t done, int32_t total, uint32_t started, bool bytes,
                       char const *map = nullptr);

static inline void NNB_DownloadMeter(char const *name, int32_t done, int32_t total, uint32_t started)
{
    NNB_LevelProgress(name, done, total, started, true);
}

#if defined RENDERTYPESDL && !defined __EMSCRIPTEN__
// For transfers before the game creates its own window. Returns true while
// visible. A null caption dismisses it. The caller pumps events as usual.
bool NNB_StartupProgress(char const *caption, int64_t done, int64_t total);
#endif
