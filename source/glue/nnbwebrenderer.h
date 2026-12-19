#pragma once

#ifdef __EMSCRIPTEN__
#include "scriplib.h"

inline int32_t NNB_WebRendererBpp(int32_t setup, int32_t savedBpp)
{
#ifdef USE_OPENGL
    // Earlier web builds only saved the software renderer. Try Polymost once
    // when upgrading, then honor the renderer saved by a WebGL-capable build.
    int32_t version = 0;
    SCRIPT_GetNumber(setup, "Screen Setup", "WebRendererVersion", &version);
    return version ? savedBpp : 32;
#else
    (void)setup;
    (void)savedBpp;
    return 8;
#endif
}

inline void NNB_WriteWebRendererVersion(int32_t setup)
{
#ifdef USE_OPENGL
    SCRIPT_PutNumber(setup, "Screen Setup", "WebRendererVersion", 1, false, false);
#else
    (void)setup;
#endif
}
#endif
