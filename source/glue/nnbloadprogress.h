#pragma once

#include <stdint.h>

// Schedule the next cache progress picture from the end of the last one.
// On a slow display the picture itself can take longer than the interval.
// Drawing again for every tile can then outlast the host's join timeout.
struct nnb_loadprogress_t
{
    uint32_t last, interval;
    int displayed = -1;

    template <typename Clock, typename Draw>
    void update(int done, int total, Clock ticks, Draw draw, bool force = false)
    {
        if (total <= 0 || done < 0 || (!force && ticks() - last < interval))
            return;
        int const percent = done >= total ? 100 : (int)(100LL * done / total);
        if (percent <= displayed)
            return;
        draw(percent);
        displayed = percent;
        last = ticks();
    }
};
