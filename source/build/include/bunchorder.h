#pragma once

#include <stdint.h>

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
        reading = !record && available && x == viewX && y == viewY;
        available = record;
        if (record)
        {
            viewX = x;
            viewY = y;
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
        if (numScans < scans || numScans > Capacity || previous > count || end > Capacity ||
            (reading && (numScans > savedScans || end > savedSpans)))
        {
            writing = reading = available = false;
            return;
        }
        for (; scans < numScans; ++scans)
        {
            if (writing)
                geometry[scans] = scan(scans);
            else if (!(geometry[scans] == scan(scans)))
            {
                reading = false;
                return;
            }
        }
        for (int i = previous; i < count; ++i, ++spans)
        {
            if (writing)
                bunch[spans] = {first[i], last[i]};
            else if (bunch[spans].first != first[i] || bunch[spans].last != last[i])
            {
                reading = false;
                return;
            }
        }
        if (writing)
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
            reading = false;
        }
        int const winner = find();
        if (writing && savedSteps < Capacity)
            choices[savedSteps++] = {scans, count, winner};
        return winner;
    }

private:
    Scan geometry[Capacity];
    struct Span { int16_t first, last; } bunch[Capacity];
    struct Choice { int scans, count, winner; } choices[Capacity];
    int viewX, viewY, savedScans, savedSpans, savedSteps;
    int scans, spans, step;
    bool available = false, writing, reading;
};
