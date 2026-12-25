#pragma once

#include <stdint.h>
#include <string.h>

// The base layer of a stacked room is clipped first for visibility, then
// again for drawing. Starting with the same viewport, each identical edge
// produces the same strips and leaves the same clipping state. Save the raw
// strips, before material, texture projection or wall-specific clipping.
template<typename Strip, int Capacity>
class SpanHistory
{
public:
    static_assert(Capacity > 0 && Capacity <= UINT16_MAX, "strip index must fit");
    enum { Query = -1 };
    struct Edge
    {
        float x0, y0, x1, y1;
        int dir;
    };
    struct Step
    {
        Edge edge;
        uint16_t first, count; // Queries use count for the visibility result.
    };

    void begin(float const *x, float const *y, int n, bool learn)
    {
        if (n < 3 || n > 6)
            return discard();
        recording = learn;
        cursor = 0;
        if (n != vertices || memcmp(x, vx, n * sizeof(float)) || memcmp(y, vy, n * sizeof(float)))
        {
            stepCount = stripCount = 0;
            vertices = n;
            memcpy(vx, x, n * sizeof(float));
            memcpy(vy, y, n * sizeof(float));
        }
        reading = stepCount != 0;
    }

    void end() { reading = recording = false; }

    bool empty(Edge const &edge) const
    {
        return reading && cursor < stepCount && !steps[cursor].count &&
               !memcmp(&steps[cursor].edge, &edge, sizeof(Edge));
    }

    template<typename Restore>
    inline Step const *match(Edge const &edge, Restore restore)
    {
        if (!reading)
            return nullptr;
        if (cursor < stepCount && !memcmp(&steps[cursor].edge, &edge, sizeof(Edge)))
            return &steps[cursor++];

        // A door moved, the camera turned, or the two passes diverged.
        // The live clip list is still pristine. Reconstruct only the part
        // we skipped, without drawing or emitting any portal holes again.
        reading = false;
        if (cursor)
            restore(steps, cursor);
        if (recording)
        {
            if (cursor < stepCount)
                stripCount = steps[cursor].first;
            stepCount = cursor;
        }
        return nullptr;
    }

    inline void append(Edge const &edge, bool visible = false)
    {
        if (!recording)
            return;
        if (stepCount == Capacity)
            return discard();
        steps[stepCount++] = {edge, (uint16_t)stripCount, (uint16_t)visible};
    }

    inline void emit(Strip const &strip)
    {
        if (!recording)
            return;
        if (stripCount == Capacity)
            return discard();
        strips[stripCount++] = strip;
        ++steps[stepCount - 1].count;
    }

    Strip const &operator[](int i) const { return strips[i]; }

private:
    void discard()
    {
        end();
        stepCount = stripCount = 0;
    }
    float vx[6], vy[6];
    int vertices = 0, cursor = 0, stepCount = 0, stripCount = 0;
    bool recording = false, reading = false;
    Step steps[Capacity];
    Strip strips[Capacity];
};
