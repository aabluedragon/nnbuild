#pragma once

#include "nnbsimclock.h"
#include "nnbcontact.h"
#include <stdlib.h>

// Past either endpoint, require the short continuation to stay in open
// space in the current sector. Never draw through a wall, ceiling or floor.
template <typename Point>
static inline int NNB_FlightRatio(Point const &t, int32_t x0, int32_t y0, int32_t z0, int ratio, int skip = 0,
                                  int limit = NNB_FLIGHT_BEFORE)
{
    if ((unsigned)ratio <= (65536u << skip))
        return ratio;
    int const endpoint = ratio < 0 ? 0 : (65536 << skip);
    int const sect = t.sectnum;
    if ((unsigned)sect >= (unsigned)numsectors)
        return endpoint;
    int64_t const dx = (int64_t)t.x - x0, dy = (int64_t)t.y - y0, dz = (int64_t)t.z - z0;
    if (dx < -2048 || dx > 2048 || dy < -2048 || dy > 2048 || dz < -32768 || dz > 32768)
        return endpoint;
    // Test the whole extension for this segment. Testing just the current
    // fraction would let a sprite move toward a wall, then jump back to
    // the endpoint as soon as the proposed position crossed the wall.
    int const before = limit < NNB_FLIGHT_BEFORE ? limit : NNB_FLIGHT_BEFORE;
    int const after = limit < NNB_FLIGHT_AFTER ? limit : NNB_FLIGHT_AFTER;
    int const extent = ratio < 0 ? -before : endpoint + after;
    if (ratio < -before || ratio > endpoint + after)
        return endpoint;
    int64_t const x = x0 + ((dx * extent) >> (16 + skip));
    int64_t const y = y0 + ((dy * extent) >> (16 + skip));
    int64_t const z = z0 + ((dz * extent) >> (16 + skip));
    if (x < INT32_MIN || x > INT32_MAX || y < INT32_MIN || y > INT32_MAX || z < INT32_MIN || z > INT32_MAX)
        return endpoint;
    if (inside(x, y, sect) != 1 || z < getceilzofslope(sect, x, y) || z > getflorzofslope(sect, x, y)
        || !cansee(t.x, t.y, t.z, sect, x, y, z, sect))
        return endpoint;
    return ratio;
}

// Advance once per picture. Mirror and sprite passes use exactly the same
// fraction. Speculative passes still capture the actual simulation endpoints.
struct nnb_spritemotion_t
{
    nnb_flightclock_t clock{};
    int frameRatio = 65536;
    int delta = 0;
    vec3_t eye{};
    int eyeSector = -1, clearance = 0;

    // The local view can be several ticks ahead of other players. Leave
    // room for the viewer's collision radius and half a body at contact.
    void camera(int x, int y, int z, int sect, int clipdist)
    {
        if (!g_nnbAhead && clock.valid && (unsigned)sect < (unsigned)numsectors)
        {
            eye = {x, y, z};
            eyeSector = sect;
            clearance = clipdist * 6;
        }
    }

    void begin(bool multiplayer, int32_t tick, double tickMs, int ratio)
    {
        if (g_nnbAhead)
            return;
        double const now = multiplayer ? timerGetFractionalTicks() : 0.;
        double const elapsed = now - clock.ms;
        int64_t const advance = (int64_t)tick - clock.tick;
        current ^= 1;
        pictures[current].count = 0;
        if (!clock.valid || elapsed < 0 || elapsed > 2 * tickMs || advance < 0 || advance > 4)
            pictures[current ^ 1].count = 0;
        moved = advance > 0;
        step = fmax(8., elapsed * 8.);
        frameRatio = ratio;
        eyeSector = -1;
        if (!multiplayer || tickMs <= 0)
        {
            clock.valid = false;
            delta = 0;
            return;
        }
        delta = NNB_FlightStep(clock, tick, now, tickMs, ratio) - ratio;
    }

    int flight(int ratio) const { return g_nnbAhead ? ratio : ratio + delta; }

    int player(int ratio, int sect, vec3_t const &pos, vec3_t const &old) const
    {
        if (g_nnbAhead || (!delta && eyeSector < 0))
            return ratio;

        // A body may continue only a short way beyond an observed step.
        // Never project a spawn, lift jump or teleport along the old path.
        int64_t const dx = (int64_t)pos.x - old.x, dy = (int64_t)pos.y - old.y, dz = (int64_t)pos.z - old.z;
        if (!nnb_contact_t::continuous(dx, dy, dz))
            return ratio;
        int blended = ratio + delta;
        if (delta && (unsigned)blended > 65536)
            blended = extend(blended, ratio, sect, pos, old, dx, dy, dz);

        // A retreating player can be clear of us at the current tick but
        // inside our view when drawn at the older world fraction. Shorten
        // only that part of the segment, using clipmove's square bounds.
        // Never push the sprite beyond its current position or affect hits.
        if (eyeSector >= 0 && eyeSector == sect && blended != 65536 &&
            llabs((int64_t)pos.z - eye.z) < (64 << 8))
        {
            int64_t const back = NNB_ContactFraction((int64_t)pos.x - eye.x, (int64_t)pos.y - eye.y,
                                                      -dx, -dy, 65536LL - blended, clearance);
            return (int)(65536 - back);
        }
        return blended;
    }

    // Two ticks can arrive together just as a running opponent stops.
    // Both endpoints then contain the stopped position. No interpolation
    // ratio can recover the missing movement. Keep the last picture for
    // a short, bounded approach on the same side of the walls.
    template <typename Body>
    void follow(int id, Body &body) { follow(id, body, body.z); }

    // Some games bob the feet below the floor. Use the player's eye
    // height for the horizontal clearance test in those games.
    template <typename Body>
    void follow(int id, Body &body, int z)
    {
        if (!clock.valid || g_nnbAhead || id < 0)
            return;
        auto const point = observed(id, body.sectnum, body.x, body.y, z);
        auto &out = pictures[current];
        int const index = out.find(id);
        if (index < picture_t::capacity)
        {
            out.entries[index] = {id, (int)body.sectnum, point, point.x != body.x || point.y != body.y};
            if (index == out.count)
                ++out.count;
        }
        body.x = point.x;
        body.y = point.y;
    }

    // Contacts, mirrors and the sprite pass all read the same previous
    // picture. Diagnostics can inspect a point without recording it.
    vec3_t observed(int id, int sect, int x, int y, int z) const
    {
        vec3_t const target{x, y, z};
        if (!clock.valid || g_nnbAhead || (unsigned)sect >= (unsigned)numsectors)
            return target;
        auto const &previous = pictures[current ^ 1];
        int const index = previous.find(id);
        if (index == previous.count)
            return target;
        auto const &last = previous.entries[index];
        if (last.sect != sect || (!moved && !last.catchingUp))
            return target;
        auto const &p = last.point;
        int64_t const dx = (int64_t)x - p.x, dy = (int64_t)y - p.y;
        if (!nnb_contact_t::continuous(dx, dy, (int64_t)z - p.z))
            return target;
        int64_t const length2 = dx * dx + dy * dy;
        if (length2 <= step * step || (!last.catchingUp && length2 <= 64 * 64))
            return target;

        // Never hold the sprite back by more than 192 units. If the eye
        // has moved toward the player, keep the same clearance as player().
        double const length = sqrt((double)length2);
        double const remaining = fmin(length - step, 192.) / length;
        int32_t nx = x - (int32_t)(dx * remaining), ny = y - (int32_t)(dy * remaining);
        if (eyeSector == sect && llabs((int64_t)z - eye.z) < (64 << 8))
        {
            int64_t const back = NNB_ContactFraction((int64_t)x - eye.x, (int64_t)y - eye.y,
                                                       nx - x, ny - y, 65536, clearance);
            nx = x + ((back * (nx - x)) >> 16);
            ny = y + ((back * (ny - y)) >> 16);
        }
        if (inside(nx, ny, sect) != 1 || z < getceilzofslope(sect, nx, ny) || z > getflorzofslope(sect, nx, ny)
            || !cansee(x, y, z, sect, nx, ny, z, sect))
            return target;
        return {nx, ny, z};
    }

private:
    struct picture_t
    {
        struct entry_t { int id, sect; vec3_t point; bool catchingUp; };
        enum { capacity = 32 };
        entry_t entries[capacity];
        int count;

        int find(int id) const
        {
            for (int i = 0; i < count; ++i)
                if (entries[i].id == id)
                    return i;
            return count;
        }
    } pictures[2]{};
    int current = 0;
    double step = 0.;
    bool moved = false;

    static int extend(int blended, int ratio, int sect, vec3_t const &pos, vec3_t const &old,
                      int64_t dx, int64_t dy, int64_t dz)
    {
        // Stay within 96 map units of the segment even on a fast run.
        int const distance = abs((int)dx) + abs((int)dy) + abs((int)dz) / 16;
        if (!distance)
            return ratio;
        int const extra = (96 * 65536) / distance;
        int const bounded = blended < -extra ? -extra : blended > 65536 + extra ? 65536 + extra : blended;
        struct Point { int32_t x, y, z, sectnum; };
        return NNB_FlightRatio(Point{pos.x, pos.y, pos.z, sect}, old.x, old.y, old.z, bounded, 0, extra);
    }
};
