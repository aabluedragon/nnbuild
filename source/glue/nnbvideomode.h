#pragma once

// Keep the mode that the engine actually created. It may have chosen a
// different size or fallen back to software, especially in the browser.
struct nnb_videomode_t
{
    int32_t width, height, depth, fs;

    bool operator==(nnb_videomode_t const &other) const
    {
        return width == other.width && height == other.height && depth == other.depth && fs == other.fs;
    }
};

static inline nnb_videomode_t NNB_CurrentVideoMode()
{
    return {xres, yres, bpp, fullscreen};
}

// Menus with separate resolution, renderer and fullscreen controls show
// one entry per size. Always keep the active size, including a resized
// window or browser canvas missing from the list of display modes.
struct nnb_resolution_t
{
    enum { Fullscreen = 1, Windowed = 2 };
    int32_t xdim, ydim, flags, bppmax;
    char name[24];

    nnb_videomode_t mode(bool gpu, bool fs) const
    {
        return {xdim, ydim, gpu ? bppmax : 8, fs && (flags & Fullscreen)};
    }
};

template <typename Mode, size_t Capacity>
static inline int NNB_VideoResolutions(Mode const *modes, int count, nnb_videomode_t current,
                                       nnb_resolution_t (&out)[Capacity], int32_t &selected,
                                       char const **labels = nullptr, int minDepth = 8)
{
    int used = 0;
    int flags = current.fs ? nnb_resolution_t::Fullscreen : nnb_resolution_t::Windowed;
    int depth = current.depth;
    selected = -1;
    for (int i = 0; i < count; ++i)
    {
        auto const &m = modes[i];
        if (m.bpp < minDepth || m.xdim <= 0 || m.ydim <= 0)
            continue;
        int const bit = (m.fs & 1) ? nnb_resolution_t::Fullscreen : nnb_resolution_t::Windowed;
        flags |= bit;
        if (m.bpp > depth)
            depth = m.bpp;
        int j = 0;
        while (j < used && (out[j].xdim != m.xdim || out[j].ydim != m.ydim))
            ++j;
        if (j == used)
        {
            if (used == (int)Capacity)
                continue;
            out[used++] = {m.xdim, m.ydim, 0, m.bpp, {}};
        }
        out[j].flags |= bit;
        if (m.bpp > out[j].bppmax)
            out[j].bppmax = m.bpp;
        if (m.xdim == current.width && m.ydim == current.height)
            selected = j;
    }
    if (selected < 0 && current.width > 0 && current.height > 0)
    {
        // Blood's cycle control has fewer slots than the engine mode list.
        selected = used < (int)Capacity ? used++ : used - 1;
        out[selected] = {current.width, current.height, flags, depth, {}};
    }
    if (selected < 0)
        selected = 0;
    if (labels)
        for (int i = 0; i < used; ++i)
        {
            auto &r = out[i];
            Bsnprintf(r.name, sizeof(r.name), "%d x %d%s", r.xdim, r.ydim,
                      (r.flags & nnb_resolution_t::Fullscreen) ? "" : " Win");
            labels[i] = r.name;
        }
    return used;
}

enum nnb_vidfield_t { NNB_RESOLUTION, NNB_RENDERER, NNB_FULLSCREEN };

// Keep the pending size by value. Resizable windows and browser canvases
// need not occur in the mode list, which can itself change on a mode switch.
template <typename Mode>
static inline nnb_videomode_t NNB_CycleVideoMode(nnb_videomode_t selected, nnb_vidfield_t field, bool back,
                                                 Mode const *modes, int count)
{
    int const fs = field == NNB_FULLSCREEN ? !selected.fs : selected.fs;
    int choice = -1;
    int64_t best = 0;
    for (int i = 0; i < count; ++i)
    {
        auto const &m = modes[i];
        if ((m.fs & 1) != fs)
            continue;
        int64_t step;
        if (field == NNB_FULLSCREEN)
        {
            if ((m.bpp == 8) != (selected.depth == 8))
                continue;
            step = m.bpp == selected.depth ? 0 : 1;
        }
        else
        {
            if (field == NNB_RESOLUTION && m.bpp != selected.depth)
                continue;
            step = field == NNB_RENDERER ? m.bpp - selected.depth :
                (int64_t)(m.xdim - selected.width) * (MAXYDIM + 1) + (m.ydim - selected.height);
            if (!step)
                continue;
            if (back)
                step = -step;
            // Wrap after the last choice in the requested direction.
            if (step < 0)
                step += (int64_t)(MAXXDIM + 1) * (MAXYDIM + 1);
        }
        if (choice < 0 || step < best)
            choice = i, best = step;
    }
    if (choice >= 0)
    {
        selected.fs = fs;
        selected.depth = modes[choice].bpp;
        if (field == NNB_RESOLUTION)
        {
            selected.width = modes[choice].xdim;
            selected.height = modes[choice].ydim;
        }
    }
    return selected;
}

template <typename Setup>
static inline void NNB_StoreVideoMode(Setup &setup)
{
    setup.xdim = xres;
    setup.ydim = yres;
    setup.bpp = bpp;
    setup.fullscreen = fullscreen;
}

enum nnb_vidresult_t { NNB_VIDEO_INVALID, NNB_VIDEO_FAILED, NNB_VIDEO_RESTORED, NNB_VIDEO_APPLIED };

// A failed mode switch may already have released renderer resources.
// Force reconstruction even if the old dimensions still match. Restore
// any menu-specific settings before attempting to open the old mode.
template <typename Undo>
static inline nnb_vidresult_t NNB_ApplyVideoMode(nnb_videomode_t mode, int scale, Undo undo)
{
    nnb_videomode_t const old = NNB_CurrentVideoMode();
    int const oldRenderer = videoGetRenderMode(), oldScale = upscalefactor;
    if (videoSetGameMode(mode.fs, mode.width, mode.height, mode.depth, scale) == 0)
        return NNB_VIDEO_APPLIED;
    undo();
    videoResetMode();
    if (videoSetGameMode(old.fs, old.width, old.height, old.depth, oldScale) != 0)
        return NNB_VIDEO_FAILED;
    if (videoGetRenderMode() != oldRenderer)
        videoSetRenderMode(oldRenderer);
    return NNB_VIDEO_RESTORED;
}

static inline bool NNB_ParseVideoMode(osdcmdptr_t parm, nnb_videomode_t &next)
{
    if (!parm || parm->numparms < 1 || parm->numparms > 4)
        return false;
    int32_t *args[] = {&next.width, &next.height, &next.depth, &next.fs};
    for (int i = 0; i < parm->numparms; ++i)
    {
        int const field = parm->numparms == 1 ? 2 : i;
        char *end = nullptr;
        long const value = Bstrtol(parm->parms[i], &end, 10);
        if (end == parm->parms[i] || *end || value < 0 ||
            (field == 0 && value > MAXXDIM) || (field == 1 && value > MAXYDIM) ||
            (field < 2 && !value) || (field == 2 && value != 8 && value != 16 && value != 32))
            return false;
        *args[field] = field == 3 ? (value != 0) : (int32_t)value;
    }
    return true;
}

static inline nnb_vidresult_t NNB_VideoCommand(osdcmdptr_t parm, int scale)
{
    nnb_videomode_t next = NNB_CurrentVideoMode();
    if (!NNB_ParseVideoMode(parm, next))
        return NNB_VIDEO_INVALID;
    return NNB_ApplyVideoMode(next, scale, [] {});
}
