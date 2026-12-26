#pragma once

#ifdef __EMSCRIPTEN__
// One host per browser tab. Keep the loading screen through the first
// snapshot, map transfer and level initialization. Later map changes
// already have an in-game progress display.
extern bool g_webJoining;
void nnb_webJoinProgress(int percent, const char *download = nullptr, bool loading = false);
void nnb_webJoinPlaying();
#endif
