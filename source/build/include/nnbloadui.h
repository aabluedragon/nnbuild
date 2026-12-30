#pragma once

#include <stdint.h>

// Queue measured work for the next video page. Downloads can span normal
// game frames while the server is still running the preceding map.
// During a web join, the browser overlay covers the in-game title. Pass
// that title separately to identify the destination above the same meter.
void NNB_LevelProgress(char const *name, int32_t done, int32_t total, uint32_t started, bool bytes,
                       char const *map = nullptr);
void NNB_CatchUpProgress(int32_t simulated, int32_t made, int32_t received);
void NNB_CatchUpKey(int id, int received, int total, uint32_t now);

// Keep the meter on the waiting screen too. A peer can take longer than
// the local cache pass. Never make a finished local load go back to zero.
static inline void NNB_MapWaitProgress(char const *map, bool loaded, uint32_t started)
{
    NNB_LevelProgress(loaded ? "Map ready" : "Opening map", loaded ? 1 : 0, 1, started, false, map);
}

static inline void NNB_DownloadMeter(char const *name, int32_t done, int32_t total, uint32_t started)
{
    NNB_LevelProgress(name, done, total, started, true);
}

#if defined RENDERTYPESDL && !defined __EMSCRIPTEN__
// For transfers before the game creates its own window. Returns true while
// visible. A null caption dismisses it. The caller pumps events as usual.
bool NNB_StartupProgress(char const *caption, int64_t done, int64_t total);
#endif
