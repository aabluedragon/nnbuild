#pragma once

// Also used before a setup file exists. Native OpenGL builds keep their
// usual default. In a browser the player can opt into Polymost in Video Setup.
#if defined(USE_OPENGL) && !defined(__EMSCRIPTEN__)
static constexpr int NNB_DEFAULT_SCREEN_BPP = 32;
#else
static constexpr int NNB_DEFAULT_SCREEN_BPP = 8;
#endif

#ifdef __EMSCRIPTEN__
#include "scriplib.h"

// Version 1 automatically promoted even old software profiles to WebGL.
// Reset those once, then keep the player's choice across visits.
static constexpr int NNB_WEB_RENDERER_VERSION = 2;

inline int32_t NNB_WebRendererBpp(int32_t setup, int32_t savedBpp)
{
#ifdef USE_OPENGL
    int32_t version = 0;
    SCRIPT_GetNumber(setup, "Screen Setup", "WebRendererVersion", &version);
    return version >= NNB_WEB_RENDERER_VERSION && savedBpp == 32 ? 32 : NNB_DEFAULT_SCREEN_BPP;
#else
    (void)setup;
    (void)savedBpp;
    return 8;
#endif
}

inline void NNB_WriteWebRendererVersion(int32_t setup)
{
#ifdef USE_OPENGL
    SCRIPT_PutNumber(setup, "Screen Setup", "WebRendererVersion", NNB_WEB_RENDERER_VERSION, false, false);
#else
    (void)setup;
#endif
}
#endif
