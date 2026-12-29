#pragma once

#include <stdint.h>

// Schedule the next cache progress picture from the end of the last one.
// On a slow display the picture itself can take longer than the interval.
// Drawing again for every tile can then outlast the host's join timeout.
struct nnb_loadprogress_t
{
    uint32_t last, interval;
    bool showMidpoint = false;
    int displayed = -1;

    template <typename Clock, typename Draw>
    void update(int done, int total, Clock ticks, Draw draw, bool force = false)
    {
        if (total <= 0 || done < 0)
            return;
        // Even a hot cache can complete within one redraw interval. Show
        // its measured halfway point once, without slowing every tile down.
        bool const midpoint = showMidpoint && displayed < 50 && 2LL * done >= total;
        if (!force && !midpoint && ticks() - last < interval)
            return;
        int const percent = done >= total ? 100 : (int)(100LL * done / total);
        if (percent <= displayed)
            return;
        draw(percent);
        displayed = percent;
        last = ticks();
    }
};
