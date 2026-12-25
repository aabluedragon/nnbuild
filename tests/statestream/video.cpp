// c++ -std=c++14 -Isource/glue tests/statestream/video.cpp -o /tmp/nnb-video
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// Model the engine's active mode independently of the game's saved choice.
static int32_t xres = 1280, yres = 720, bpp = 32, fullscreen = 1, upscalefactor = 2;
static int renderer = 3, failures, resets, calls, borderless;
static bool software;
static constexpr int MAXXDIM = 10240, MAXYDIM = 4320;
static int videoGetRenderMode() { return renderer; }
static void videoSetRenderMode(int mode) { renderer = bpp == 8 ? 0 : mode; }
static void videoResetMode() { ++resets; }
static int videoSetGameMode(int fs, int width, int height, int depth, int scale)
{
    ++calls;
    if (failures)
    {
        --failures;
        // Even a failed switch can change the engine's global state.
        xres = yres = 0;
        bpp = 8;
        renderer = upscalefactor = 0;
        return -1;
    }
    assert(!borderless);
    xres = width < 640 ? 640 : width;
    yres = height < 400 ? 400 : height;
    bpp = software ? 8 : depth;
    fullscreen = fs;
    upscalefactor = scale;
    renderer = bpp == 8 ? 0 : 3;
    return 0;
}

struct Cmd { int numparms; char const *parms[4]; };
using osdcmdptr_t = Cmd const *;
#define Bstrtol std::strtol
#define Bsnprintf std::snprintf
#include "nnbvideomode.h"

int main()
{
    // Custom window sizes have no index, even if a different depth has
    // that size. The old fullscreen search could never reach its sentinel.
    struct Mode { int xdim, ydim, bpp, fs; };
    Mode const modes[] = {{800, 600, 32, 0}, {1280, 720, 32, 0}, {640, 480, 32, 0},
                          {800, 600, 8, 0}, {640, 480, 8, 1}, {800, 600, 32, 1}};
    nnb_videomode_t const custom{934, 552, 32, 0};
    auto cycle = [&](nnb_videomode_t from, nnb_vidfield_t field, bool back = false) {
        return NNB_CycleVideoMode(from, field, back, modes, 6);
    };
    auto full = cycle(custom, NNB_FULLSCREEN);
    assert(full.width == 934 && full.height == 552 && full.fs && full.depth == 32);
    assert(cycle(full, NNB_FULLSCREEN) == custom);
    auto classic = cycle(custom, NNB_RENDERER);
    assert(classic.depth == 8 && classic.width == 934 && classic.height == 552 && !classic.fs);
    assert(cycle(classic, NNB_RENDERER, true) == custom);
    assert(cycle(custom, NNB_RESOLUTION, true).width == 800);
    auto largest = cycle(custom, NNB_RESOLUTION);
    assert(largest.width == 1280 && largest.height == 720);
    auto smallest = cycle(largest, NNB_RESOLUTION);
    assert(smallest.width == 640 && cycle(smallest, NNB_RESOLUTION, true) == largest);
    assert(NNB_CycleVideoMode(custom, NNB_RENDERER, false, modes, 3) == custom);
    assert(NNB_CycleVideoMode(custom, NNB_RESOLUTION, false, modes, 0) == custom);
    assert(NNB_CycleVideoMode(custom, NNB_FULLSCREEN, false, modes, 4) == custom);

    // Blood and RR combine renderer depths and window choices at a size.
    // A resized window is still selectable when the UI list is at capacity.
    nnb_resolution_t list[4];
    int32_t selected;
    char const *labels[4];
    assert(NNB_VideoResolutions(modes, 6, classic, list, selected, labels) == 4);
    assert(selected == 3 && !std::strcmp(labels[selected], "934 x 552"));
    assert(list[selected].mode(true, false) == custom);
    assert(list[selected].mode(false, false) == classic);
    assert(list[0].mode(true, true).fs && list[0].mode(true, true).depth == 32);
    assert(!list[1].mode(false, true).fs && !std::strcmp(labels[1], "1280 x 720 Win"));
    assert(NNB_VideoResolutions(modes, 6, largest, list, selected, labels) == 3);
    assert(selected == 1 && list[selected].mode(true, false) == largest);
    nnb_resolution_t shortList[2];
    assert(NNB_VideoResolutions(modes, 6, custom, shortList, selected) == 2);
    assert(selected == 1 && shortList[selected].mode(true, false) == custom);
    assert(NNB_VideoResolutions(modes, 0, classic, list, selected) == 1);
    assert(selected == 0 && list[0].mode(true, true) == classic);
    assert(NNB_VideoResolutions(modes + 3, 3, custom, list, selected, nullptr, 15) == 2);
    assert(selected == 1 && list[0].xdim == 800);

    struct Setup { int xdim, ydim, bpp, fullscreen; } setup{};
    Cmd const change{4, {"800", "600", "8", "0"}};
    Cmd const gpu{1, {"32"}};
    Cmd const small{2, {"320", "200"}};
    Cmd const badSize{2, {"640x", "480"}};
    Cmd const badDepth{1, {"0"}};
    Cmd const huge{2, {"99999999999", "600"}};
    // SW resolves -cmd and saved settings before opening its window.
    // Requests can be combined without touching the live renderer.
    nnb_videomode_t startup{1024, 768, 8, 1};
    assert(NNB_ParseVideoMode(&change, startup));
    assert(NNB_ParseVideoMode(&gpu, startup));
    assert((startup == nnb_videomode_t{800, 600, 32, 0}));
    assert(!NNB_ParseVideoMode(&badDepth, startup));
    assert(!NNB_ParseVideoMode(&huge, startup));
    assert(NNB_VideoCommand(&badSize, 1) == NNB_VIDEO_INVALID);
    assert(NNB_VideoCommand(&badDepth, 1) == NNB_VIDEO_INVALID);
    assert(NNB_VideoCommand(&huge, 1) == NNB_VIDEO_INVALID);
    assert(calls == 0);

    renderer = 4;
    failures = 1;
    borderless = 1;
    assert(NNB_ApplyVideoMode({800, 600, 8, 0}, 1, [] { borderless = 0; }) == NNB_VIDEO_RESTORED);
    assert(renderer == 4 && upscalefactor == 2 && resets == 1 && calls == 2);
    NNB_StoreVideoMode(setup);
    assert(setup.xdim == 1280 && setup.ydim == 720 && setup.bpp == 32 && setup.fullscreen == 1);
    assert(NNB_VideoCommand(&change, 1) == NNB_VIDEO_APPLIED);
    assert(xres == 800 && yres == 600 && bpp == 8 && fullscreen == 0);
    assert(NNB_VideoCommand(&gpu, 1) == NNB_VIDEO_APPLIED);
    assert(bpp == 32 && renderer == 3 && xres == 800 && yres == 600);
    software = true;
    assert(NNB_VideoCommand(&small, 1) == NNB_VIDEO_APPLIED);
    NNB_StoreVideoMode(setup);
    assert(setup.xdim == 640 && setup.ydim == 400 && setup.bpp == 8 && setup.fullscreen == 0);
    failures = 2;
    assert(NNB_VideoCommand(&gpu, 1) == NNB_VIDEO_FAILED);
    assert(resets == 2);
}
