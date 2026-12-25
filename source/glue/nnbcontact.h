#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <math.h>

// Project a nearby blocking sprite for a local prediction tick. A body
// pushing against another can still have a large velocity on the blocked
// axis. Continue only the part that actually moved during the last tick.
static inline int NNB_ContactStep(int velocity, int64_t travelled, int ticks)
{
    if (ticks <= 0 || travelled > 512 || travelled < -512 || velocity * travelled <= 0)
        return 0;
    int const sign = travelled > 0 ? 1 : -1;
    int64_t const speed = (int64_t)velocity * sign;
    int64_t const step = speed < travelled * sign ? speed : travelled * sign;
    // Match the remote player view's 96-unit cap on a single axis.
    int64_t const advance = step * ticks;
    return sign * (advance < 96 ? (int)advance : 96);
}

// Build clips a facing sprite against a square of half-width equal to
// the sum of the two radii. Keep the separating axis outside that square
// before clipmove sees it. A collider starting inside has no entry edge
// for the player's next step to hit. Allow sliding along the other axis.
static inline void NNB_LimitContact(int rx, int ry, int separation, int &dx, int &dy)
{
    auto limit = [separation](int position, int &delta) {
        if (position >= separation && delta < separation - position)
            delta = separation - position;
        if (position <= -separation && delta > -separation - position)
            delta = -separation - position;
    };
    if (rx * (int64_t)rx >= ry * (int64_t)ry)
        limit(rx, dx);
    else
        limit(ry, dy);
}

// Starting at (x,y) relative to a player, how far along a 16.16
// interpolation can we go without ending inside that player's square?
// Keep the full movement if the endpoint is clear. Never extend it.
static inline int64_t NNB_ContactFraction(int64_t x, int64_t y, int64_t dx, int64_t dy,
                                          int64_t fraction, int clearance)
{
    int64_t const distance = llabs(x) > llabs(y) ? llabs(x) : llabs(y);
    int64_t const limit = distance < clearance ? distance : clearance;
    if (llabs(x + ((fraction * dx) >> 16)) >= limit || llabs(y + ((fraction * dy) >> 16)) >= limit)
        return fraction;

    // Either separating axis suffices. Stop on the last one to enter.
    auto room = [limit](int64_t p, int64_t d) -> int64_t {
        return d && llabs(p) >= limit ? (llabs(p) - limit) * 65536 / llabs(d) : 0;
    };
    int64_t const rx = room(x, dx), ry = room(y, dy);
    int64_t const allowed = rx > ry ? rx : ry;
    return fraction < 0 ? -allowed : allowed;
}

#ifdef build_h_
// A correction can be drawing hundreds of units behind another player's
// newest tick. Clip against the player in this picture. The simulation,
// projectile collision and hit detection continue to use the real sprite.
struct nnb_contact_t
{
    int32_t x, y, z;
    int sectnum, clipdist, cstat;

    static bool continuous(int64_t dx, int64_t dy, int64_t dz)
    {
        return dx >= -512 && dx <= 512 && dy >= -512 && dy <= 512 && dz >= -8192 && dz <= 8192;
    }

    template <typename Body>
    static nnb_contact_t at(Body const &s, vec3_t const &pos, vec3_t const &old, int ratio)
    {
        nnb_contact_t body{s.x, s.y, s.z, s.sectnum, s.clipdist, s.cstat};
        int64_t const dx = (int64_t)pos.x - old.x, dy = (int64_t)pos.y - old.y, dz = (int64_t)pos.z - old.z;
        if (ratio == 65536 || !continuous(dx, dy, dz))
            return body;

        // The sprite can be at the feet while the player position is at
        // eye height. Move it by the same fraction as the renderer does.
        int64_t const back = 65536LL - ratio;
        int64_t const x = body.x - ((back * dx) >> 16), y = body.y - ((back * dy) >> 16), z = body.z - ((back * dz) >> 16);
        if (x >= INT32_MIN && x <= INT32_MAX && y >= INT32_MIN && y <= INT32_MAX && z >= INT32_MIN && z <= INT32_MAX)
            body.x = (int32_t)x, body.y = (int32_t)y, body.z = (int32_t)z;
        return body;
    }
};

static inline double NNB_ContactFrameStep(double frameMs)
{
    return fmax(16., 12. * frameMs);
}

static inline bool NNB_ContactAdvance(int64_t x, int64_t y, int64_t dx, int64_t dy,
                                      double step, int32_t &tx, int32_t &ty)
{
    double const length = hypot((double)dx, (double)dy);
    double const part = length > step ? step / length : 1.;
    // Round toward the starting point to keep both axes within the budget.
    int64_t const nx = x + (int64_t)(dx * part), ny = y + (int64_t)(dy * part);
    if ((nx == tx && ny == ty) || nx < INT32_MIN || nx > INT32_MAX || ny < INT32_MIN || ny > INT32_MAX)
        return false;
    tx = (int32_t)nx;
    ty = (int32_t)ny;
    return true;
}

// Two clear endpoints can still be on opposite sides of a player.
// Return a waypoint on the same side as the previous eye. Approaching
// the next visible corner lets the eye get around a stationary player.
static inline bool NNB_ContactSlide(int32_t x, int32_t y, int32_t bx, int32_t by, int radius,
                                    double frameMs, int32_t &tx, int32_t &ty)
{
    int64_t ax = (int64_t)x - bx, ay = (int64_t)y - by;
    int64_t ex = (int64_t)tx - bx, ey = (int64_t)ty - by;
    int64_t const start = llabs(ax) > llabs(ay) ? llabs(ax) : llabs(ay);
    int64_t const end = llabs(ex) > llabs(ey) ? llabs(ex) : llabs(ey);
    if (radius <= 0 || start > 4 * radius || end > 4 * radius || (x == tx && y == ty))
        return false;

    // A moving body can overtake the previous eye between pictures.
    // Recover to the nearest face first, charging that distance against
    // this frame's movement. When even the target is inside, aim for
    // the same quarter-radius margin as the ordinary clearance check.
    int const edge = end < radius ? radius + radius / 4 : radius;
    auto toFace = [edge](int64_t &u, int64_t &v, int64_t towardX, int64_t towardY) {
        bool const centered = !u && !v;
        int64_t const ux = centered ? towardX : u, vy = centered ? towardY : v;
        if (llabs(ux) >= llabs(vy))
            u = ux < 0 ? -edge : edge;
        else
            v = vy < 0 ? -edge : edge;
    };
    double step = NNB_ContactFrameStep(frameMs);
    if (start < edge)
    {
        toFace(ax, ay, ex, ey);
        if (edge - start >= step)
            return NNB_ContactAdvance(x, y, bx + ax - x, by + ay - y, step, tx, ty);
        step -= edge - start;
    }
    if (end < edge)
        toFace(ex, ey, ax, ay);

    // Separation along either box axis or the segment's normal rules
    // out an intersection. Staying on the boundary is fine.
    int64_t dx = ex - ax, dy = ey - ay;
    int const margin = start < edge || end < edge ? edge :
        (int)fmin(radius * 1.25, fmin((double)start, (double)end));
    bool const crosses = (ax < margin || ex < margin) && (ax > -margin || ex > -margin) &&
        (ay < margin || ey < margin) && (ay > -margin || ey > -margin) &&
        llabs(ax * dy - ay * dx) < margin * (llabs(dx) + llabs(dy));
    if (crosses)
    {
        int64_t best = INT64_MAX;
        for (int i = 0; i < 4; ++i)
        {
            int const sx = (i & 1) ? 1 : -1, sy = (i & 2) ? 1 : -1;
            if (sx * ax < margin && sy * ay < margin)
                continue;
            int64_t const cx = sx * margin, cy = sy * margin;
            if (cx == ax && cy == ay)
                continue;
            int64_t const cost = (ex - cx) * (ex - cx) + (ey - cy) * (ey - cy);
            if (cost < best)
                best = cost, dx = cx - ax, dy = cy - ay;
        }
    }

    return NNB_ContactAdvance(bx + ax, by + ay, dx, dy, step, tx, ty);
}

// A genuine correction can put the eye inside another player even
// before sprite interpolation. Shorten only the displayed correction
// from the local walk. Check the new point against the level as well.
struct nnb_viewpath_t
{
    int32_t x, y;

    template <typename Gap, typename Players>
    void clip(Gap &gap, int32_t &tx, int32_t &ty, int32_t z, int sect, Players others) const
    {
        // An ordinary stride uses its own timing. Only route an abrupt
        // change at contact and the rest of that same correction.
        bool const continuing = gap.aroundPlayer;
        gap.aroundPlayer = false;
        auto tooFar = [&](int32_t px, int32_t py) {
            double const dx = (double)px - gap.eyeX, dy = (double)py - gap.eyeY;
            double const limit = fmax(32., 12. * gap.frameMs);
            return gap.frameMs >= 0 && (continuing || dx * dx + dy * dy > limit * limit);
        };
        if ((tx == x && ty == y && !tooFar(tx, ty)) || (unsigned)sect >= (unsigned)numsectors)
            return;
        auto nearby = [&](auto const &body) {
            return body.sectnum == sect && (body.cstat & (1 | 32768)) == 1 &&
                   llabs((int64_t)body.z - z) < (64 << 8);
        };
        int64_t const dx = (int64_t)tx - x, dy = (int64_t)ty - y;
        int64_t ratio = 65536;
        // A shorter path can end inside a different player. Each reduction
        // clears one more body for the rest of the path toward (x,y).
        int64_t previous = ratio + 1;
        while ((dx || dy) && ratio && ratio < previous)
        {
            previous = ratio;
            others([&](auto const &body) {
                if (nearby(body))
                    ratio = NNB_ContactFraction((int64_t)x - body.x, (int64_t)y - body.y,
                                                dx, dy, ratio, body.clipdist * 5);
            });
        }
        int32_t const safeX = x + ((ratio * dx) >> 16), safeY = y + ((ratio * dy) >> 16);
        int32_t nx = safeX, ny = safeY;
        auto visible = [&](int32_t px, int32_t py) {
            return inside(px, py, sect) == 1 && z >= getceilzofslope(sect, px, py) && z <= getflorzofslope(sect, px, py)
                && cansee(tx, ty, z, sect, px, py, z, sect);
        };
        bool slide = false;
        if (tooFar(nx, ny))
        {
            others([&](auto const &body) {
                if (nearby(body))
                    slide |= NNB_ContactSlide(gap.eyeX, gap.eyeY, body.x, body.y, body.clipdist * 4, gap.frameMs, nx, ny);
            });
            // Finish the last part of the slide if the player moved out
            // of range or disappeared. Dropping it causes a second jump.
            if (continuing && !slide)
                slide = NNB_ContactAdvance(gap.eyeX, gap.eyeY, (int64_t)nx - gap.eyeX, (int64_t)ny - gap.eyeY,
                                            NNB_ContactFrameStep(gap.frameMs), nx, ny);
        }
        if (slide)
        {
            bool clear = true;
            others([&](auto const &body) {
                int const radius = body.clipdist * 4;
                if (!nearby(body))
                    return;
                auto distance = [&](int32_t px, int32_t py) {
                    int64_t const a = llabs((int64_t)px - body.x), b = llabs((int64_t)py - body.y);
                    return a > b ? a : b;
                };
                int64_t const next = distance(nx, ny);
                // If this frame cannot clear an overlap, only accept a
                // step that increases the prior separation.
                if (next < radius && next <= distance(gap.eyeX, gap.eyeY))
                    clear = false;
            });
            // A corner can be behind a wall or occupied by a third
            // player. Keep the original in-bounds correction in that case.
            if (!clear || !visible(nx, ny) || inside(gap.eyeX, gap.eyeY, sect) != 1 ||
                !cansee(gap.eyeX, gap.eyeY, z, sect, nx, ny, z, sect))
            {
                nx = safeX;
                ny = safeY;
                slide = false;
            }
        }
        if ((nx == tx && ny == ty) || (!slide && !visible(nx, ny)))
            return;

        gap.aroundPlayer = slide;
        gap.last[0] = tx = nx;
        gap.last[1] = ty = ny;
        gap.vx = gap.vy = 0;
    }
};
#endif
