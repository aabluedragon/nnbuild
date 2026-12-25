#pragma once

// Pick the next bunch of walls in the same order in both renderers.
// front(a,b) returns zero if a is closer, positive if b is closer and
// negative for disjoint or incomparable spans. The comparisons are stable
// until drawing this bunch discovers more walls.
template <typename Flag, typename Compare>
static inline int closestBunch(int count, Flag *checked, Compare front)
{
    int closest = 0;
    checked[0] = 1;
    for (int i = 1; i < count; ++i)
    {
        int const order = front(i, closest);
        checked[i] = order >= 0;
        if (order == 0)
            closest = i;
    }

    // Every bunch after the winner was already compared to it. Only the
    // earlier spans that didn't overlap a previous choice need another
    // look. A change during this pass can make any skipped span relevant.
    int end = closest;
    for (int i = 1; i < end; ++i)
    {
        if (checked[i])
            continue;
        int const order = front(i, closest);
        if (order < 0)
            continue;
        checked[i] = 1;
        if (order == 0)
        {
            closest = i;
            end = count;
            i = 0;
        }
    }
    return closest;
}
