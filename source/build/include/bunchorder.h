#pragma once

#include <stdint.h>

// A secondary game camera can be drawn on every frame. Keep it from
// evicting the player's view. The sector and width are placement hints
// only. Both histories still verify their complete inputs before reuse.
template<typename History>
class RoomViews
{
    struct View { int sector = 0, width = 0; History history; };
    View views[2];
    int current = 0;
public:
    History &active() { return views[current].history; }
    History &select(int sector, int width)
    {
        if (views[current].sector != sector || views[current].width != width)
        {
            current ^= 1;
            views[current].sector = sector;
            views[current].width = width;
        }
        return active();
    }
};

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

// A room-over-room view first visits the base layer for visibility, then
// visits it again to draw. Between choices a renderer only appends scans
// and bunches, then swaps the winning bunch with the last one and pops it.
// Verify each append before that swap. By induction the candidate lists
// match until the first difference, even as the view opens new sectors.
template<typename X, int Capacity>
class BunchOrderHistory
{
public:
    // These are all the inputs to bunchfront and wallfront besides the
    // observer's x and y. Moving walls must invalidate a previous choice.
    struct Scan
    {
        int ax, ay, bx, by, next;
        X left, right;

        bool operator==(Scan const &o) const
        {
            return ax == o.ax && ay == o.ay && bx == o.bx && by == o.by && next == o.next &&
                   left == o.left && right == o.right;
        }
    };

    void begin(bool record, int x, int y)
    {
        writing = record;
        // A new visibility pass can also reuse the previous pass's
        // decisions while every scan and candidate is still identical.
        reading = (record || available) && savedSteps && x == viewX && y == viewY;
        available = record;
        if (record)
        {
            viewX = x;
            viewY = y;
            if (!reading)
                savedScans = savedSpans = savedSteps = 0;
        }
        scans = spans = step = 0;
    }

    template<typename ReadScan>
    void append(int previous, int count, int numScans, int16_t const *first, int16_t const *last, ReadScan scan)
    {
        if (!writing && !reading)
            return;
        int const end = spans + count - previous;
        if (numScans < scans || numScans > Capacity || previous > count || end > Capacity)
        {
            writing = reading = available = false;
            savedSteps = 0;
            return;
        }
        if (reading && (numScans > savedScans || end > savedSpans) && !restartRecording())
            return;
        for (; scans < numScans; ++scans)
        {
            Scan const current = scan(scans);
            if (reading && !(geometry[scans] == current) && !restartRecording())
                return;
            if (!reading)
                geometry[scans] = current;
        }
        for (int i = previous; i < count; ++i, ++spans)
        {
            if (reading && (bunch[spans].first != first[i] || bunch[spans].last != last[i]) && !restartRecording())
                return;
            if (!reading)
                bunch[spans] = {first[i], last[i]};
        }
        if (writing && !reading)
        {
            savedScans = scans;
            savedSpans = spans;
        }
    }

    template<typename Find>
    int select(int count, Find find)
    {
        if (reading)
        {
            if (step < savedSteps && choices[step].count == count && choices[step].scans == scans)
                return choices[step++].winner;
            restartRecording();
        }
        int const winner = find();
        if (writing && savedSteps < Capacity)
            choices[savedSteps++] = {scans, count, winner};
        return winner;
    }

private:
    // On the visibility pass, keep the matching prefix and replace the
    // suffix. On the drawing pass there is no more history work to do.
    bool restartRecording()
    {
        reading = false;
        if (!writing)
            return false;
        savedScans = scans;
        savedSpans = spans;
        savedSteps = step;
        return true;
    }

    Scan geometry[Capacity];
    struct Span { int16_t first, last; } bunch[Capacity];
    struct Choice { int scans, count, winner; } choices[Capacity];
    int viewX, viewY, savedScans, savedSpans, savedSteps = 0;
    int scans, spans, step;
    bool available = false, writing, reading;
};
