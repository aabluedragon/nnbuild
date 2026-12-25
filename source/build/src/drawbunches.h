#pragma once

#include "bunchorder.h"
#include "engine_priv.h"

// Preserve the initial spans used to test visibility on a portal layer.
// Mirror preparation may already remove a bunch before the main loop.
static inline int savePortalBunches()
{
#ifdef YAX_ENABLE
    if (yax_globallev != YAX_MAXDRAWS)
    {
        for (int i = 0; i < numbunches; ++i)
        {
            bunchfirst[MAXWALLSB-1-i] = bunchfirst[i];
            bunchlast[MAXWALLSB-1-i] = bunchlast[i];
        }
        return numbunches;
    }
#endif
    return 0;
}

template<typename X, typename Flag, typename Compare, typename Draw, typename Visible>
static inline void drawVisibleBunches(int portals, X const *left, X const *right, Flag *checked,
                                      Compare front, Draw draw, Visible visible)
{
    auto const choose = [&] { return closestBunch(numbunches, checked, front); };
#ifdef YAX_ENABLE
    using History = BunchOrderHistory<X, MAXWALLSB>;
    static RoomViews<History> views;
    bool const baseLayer = numyaxbunches && yax_globallev == YAX_MAXDRAWS;
    auto &history = baseLayer ? views.select(globalcursectnum, xdimen) : views.active();
    auto const append = [&](int previous)
    {
        history.append(previous, numbunches, numscans, bunchfirst, bunchlast, [&](int i) -> typename History::Scan
        {
            auto const &a = wall[thewall[i]];
            auto const &b = wall[a.point2];
            return {a.x, a.y, b.x, b.y, bunchp2[i], left[i], right[i]};
        });
    };
    if (baseLayer)
    {
        history.begin(g_nodraw, globalposx, globalposy);
        append(0);
    }
#else
    (void)left;
    (void)right;
    (void)portals;
#endif

    while (numbunches > 0 && visible())
    {
#ifdef YAX_ENABLE
        int const previous = numbunches;
        int const closest = baseLayer ? history.select(numbunches, choose) : choose();
        bool drawIt = yax_globallev == YAX_MAXDRAWS;
        for (int i = 0; !drawIt && i < portals; ++i)
        {
            int const saved = MAXWALLSB - 1 - i;
            drawIt = bunchfirst[closest] == bunchfirst[saved] || front(saved, closest) == 0;
        }
        if (drawIt)
            draw(closest);
        if (baseLayer)
            append(previous);
#else
        int const closest = choose();
        draw(closest);
#endif
        if (automapping)
            for (int z = bunchfirst[closest]; z >= 0; z = bunchp2[z])
                bitmap_set(show2dwall, thewall[z]);

        --numbunches;
        bunchfirst[closest] = bunchfirst[numbunches];
        bunchlast[closest] = bunchlast[numbunches];
    }
}
