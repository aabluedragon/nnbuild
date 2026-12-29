#pragma once

#include "nnbcarframe.h"

// Pair the camera trace with the actual sector after interpolation. A smooth
// world-space path can still slide by a full tick relative to the walls.
static inline void NNB_TraceEdge(FILE *fp, int sect)
{
    if ((unsigned)sect >= (unsigned)numsectors)
        return;
    int const a = sector[sect].wallptr;
    if ((unsigned)a >= (unsigned)numwalls)
        return;
    int const b = wall[a].point2;
    if ((unsigned)b < (unsigned)numwalls)
        fprintf(fp, "E %d %d %d %d %d\n", sect, (int)wall[a].x, (int)wall[a].y, (int)wall[b].x, (int)wall[b].y);
}

// Keep both ends of a portal and the corresponding vertices in stacked
// rooms on the same clock. Registration and drawing must visit the same set.
template <typename Visit>
static inline void NNB_MovingWalls(int sect, bool stacked, Visit visit)
{
    auto otherSide = [&](int other) {
        visit(other);
        visit(wall[other].point2);
    };
    int const start = sector[sect].wallptr, end = start + sector[sect].wallnum;
    for (int j = start; j < end; ++j)
    {
        visit(j);
        int const other = wall[j].nextwall;
        if (other < 0)
            continue;
        otherSide(other);
        if (stacked)
            for (int plane = YAX_CEILING; plane <= YAX_FLOOR; ++plane)
            {
                int const link = yax_getnextwall(other, plane);
                if (link < 0)
                    continue;
                visit(link);
                if (wall[link].nextwall >= 0)
                    otherSide(wall[link].nextwall);
            }
    }
}

static inline bool NNB_IsTrain(int tag)
{
    return tag == SE_30_TWO_WAY_TRAIN || tag == SE_6_SUBWAY || tag == SE_14_SUBWAY_CAR;
}

// Both games store the train effector's sprite index in the sector hitag.
static inline int NNB_TrainInSector(int sect)
{
    if ((unsigned)sect >= (unsigned)numsectors)
        return -1;
    int const i = sector[sect].hitag;
    return (unsigned)i < MAXSPRITES && sprite[i].sectnum == sect && sprite[i].statnum == STAT_EFFECTOR
        && NNB_IsTrain(sprite[i].lotag) ? i : -1;
}

static inline nnb_carframe_t NNB_TrainFrame(int sect)
{
    int const i = NNB_TrainInSector(sect);
    if (i < 0)
        return {};
    int const first = sector[sect].wallptr, end = first + sector[sect].wallnum;
    if (first < 0 || first >= end || end > numwalls)
        return {};
    nnb_carframe_t car = { (int16_t)first, -1, { wall[first].x, wall[first].y }, {} };
    if (sprite[i].lotag != SE_30_TWO_WAY_TRAIN)
    {
        // A short first wall can turn by several degrees from integer
        // rounding alone. Use the longest available baseline instead.
        int64_t longest = 0;
        for (int j = first + 1; j < end; ++j)
        {
            vec2_t const v{ wall[j].x - car.start.x, wall[j].y - car.start.y };
            int64_t const length = (int64_t)v.x * v.x + (int64_t)v.y * v.y;
            if (length > longest)
            {
                longest = length;
                car.farId = j;
                car.edge = v;
            }
        }
    }
    return car;
}

// A train's windows may be separate sectors with no effector (E3L6).
// Their vertices are dragged by the car on both sides. A projectile in a
// window still belongs to this car, but one in the surrounding room does not.
static inline nnb_carframe_t NNB_TrainShotFrame(int sect)
{
    if ((unsigned)sect >= (unsigned)numsectors)
        return {};
    if (NNB_TrainInSector(sect) >= 0)
        return NNB_TrainFrame(sect);
    int const first = sector[sect].wallptr, end = first + sector[sect].wallnum;
    if (first < 0 || first >= end || end > numwalls)
        return {};
    int parent = -1;
    for (int j = first; j < end; ++j)
    {
        int const next = wall[j].nextsector;
        if (next < 0)
        {
            // An unpaired edge can share both endpoints with paired
            // edges. Two consecutive unpaired edges leave a fixed point.
            int const k = wall[j].point2;
            if (k < first || k >= end || wall[k].nextsector < 0)
                return {};
            continue;
        }
        if (parent < 0 && NNB_TrainInSector(next) < 0)
            return {};
        if (parent >= 0 && parent != next)
            return {};
        parent = next;
    }
    return NNB_TrainFrame(parent);
}

// Keep the pickups, respawn indicators and stationary props on the same
// clock as their walls, including pictures between two packets. bpos can
// be older than one tick and is not maintained for all sprite statuses.
struct nnb_traindraw_t
{
    nnb_carframe_t cars[MAXSECTORS];
    bool active;

    void capture(bool enabled)
    {
        active = enabled;
        if (!enabled)
            return;
        for (int i = headspritestat[STAT_EFFECTOR]; i >= 0; i = nextspritestat[i])
        {
            auto const &s = sprite[i];
            if (NNB_IsTrain(s.lotag) && (unsigned)s.sectnum < (unsigned)numsectors)
                cars[s.sectnum] = NNB_TrainFrame(s.sectnum);
        }
    }

    bool place(tspritetype &t, spritetype const &s) const
    {
        if ((!active && !g_nnbAhead) || s.xvel || s.statnum == STAT_PROJECTILE || s.statnum == STAT_PLAYER
            || NNB_TrainInSector(s.sectnum) < 0)
            return false;
        // The predictor records this sprite with the current simulation
        // walls, then places it in the drawn car. Its first pose must use
        // those walls too. bpos would add a second train step at birth.
        if (g_nnbAhead)
            return true;
        if (!cars[s.sectnum].valid())
            return false;
        cars[s.sectnum].placeSprite(t);
        return true;
    }
};

// The car is rebuilt from its original wall offsets each tick. Rotating
// riders by the delta with rotatepoint loses the fractional part on every
// turn. On a continuously running server even the pickups can leave the car.
//
// Split a rotation into a quarter turn and three integer shears. Subtracting
// each shear in reverse order recovers the offset exactly. Go from the old
// car angle back to that offset and then to the new angle. This also works
// for moving riders and respawns, without storing extra simulation state.
struct nnb_carrotation_t
{
    int quarter, sine, tangent;

    explicit nnb_carrotation_t(int angle)
    {
        quarter = (angle & 2047) >> 9;
        int const a = angle & 511;
        sine = sintable[a];
        tangent = (sine << 14) / (16384 + sintable[a + 512]);
    }

    static vec2_t turn(vec2_t p, int q)
    {
        switch (q & 3)
        {
        case 1: return { -p.y, p.x };
        case 2: return { -p.x, -p.y };
        case 3: return { p.y, -p.x };
        default: return p;
        }
    }

    static int scale(int x, int fraction)
    {
        return int(((int64_t)x * fraction + 8192) >> 14);
    }

    vec2_t local(vec2_t p) const
    {
        p = turn(p, -quarter);
        p.x += scale(p.y, tangent);
        p.y -= scale(p.x, sine);
        p.x += scale(p.y, tangent);
        return p;
    }

    vec2_t world(vec2_t p) const
    {
        p.x -= scale(p.y, tangent);
        p.y += scale(p.x, sine);
        p.x -= scale(p.y, tangent);
        return turn(p, quarter);
    }
};

struct nnb_subwaystep_t
{
    vec2_t pivot;
    int turn;
    bool network;
    nnb_carrotation_t from, to;

    nnb_subwaystep_t(vec2_t pivot, int angle, int delta, bool network)
        : pivot(pivot), turn(delta), network(network), from(angle - delta), to(angle) {}

    void rotate(vec2_t &p) const
    {
        if (!turn)
            return;
        if (!network)
        {
            rotatepoint(pivot, p, turn, &p);
            return;
        }
        auto const v = to.world(from.local({ p.x - pivot.x, p.y - pivot.y }));
        p = { pivot.x + v.x, pivot.y + v.y };
    }
};

// A target's old world coordinates may be hundreds of units behind
// today's train, even outside the car. Keep lag compensation history
// relative to the effector. Rewind only the target's own movement.
static inline vec2_t NNB_TrainHistory(int sect, vec2_t p, bool restore)
{
    int const i = NNB_TrainInSector(sect);
    if (i < 0)
        return p;
    auto const &s = sprite[i];
    nnb_carrotation_t const rotation(s.lotag == SE_30_TWO_WAY_TRAIN ? 0 : s.ang);
    if (!restore)
        return rotation.local({ p.x - s.x, p.y - s.y });
    auto const v = rotation.world(p);
    return { s.x + v.x, s.y + v.y };
}

// Spawn points belong to the sector, even before anyone occupies a slot.
// In particular a dedicated server starts moving the car with no players.
template <typename Start, size_t N>
static inline void NNB_MoveTrainSpawns(Start (&points)[N], int count, int16_t Start::*sectorId,
                                        int sect, int dx, int dy, nnb_subwaystep_t const *step = nullptr)
{
    for (int i = 0; i < count && i < (int)N; ++i)
        if (points[i].*sectorId == sect)
        {
            if (step && step->network && step->turn)
            {
                step->rotate(points[i].pos.xy);
                points[i].ang = (points[i].ang + step->turn) & 2047;
            }
            points[i].pos.x += dx;
            points[i].pos.y += dy;
        }
}

// When a server tick comes early or late, the presentation clock can be
// just outside the last two samples. Only continue moving train walls.
// Extending a closing door, ceiling or rotating bridge can hide the player.
struct nnb_wallblend_t
{
    int world, train;
    bool moving = false;
    uint8_t vertices[bitmap_size(MAXWALLS)];

    nnb_wallblend_t(int ratio, bool stacked) : world(ratio), train(ratio)
    {
        if ((unsigned)ratio <= 65536 || numplayers < 2)
            return;
        world = clamp(ratio, 0, 65536);
        train = clamp(ratio, -65536, 2 * 65536);
        for (int i = headspritestat[STAT_EFFECTOR]; i >= 0; i = nextspritestat[i])
        {
            auto const &s = sprite[i];
            if (!NNB_IsTrain(s.lotag) || !s.xvel || (unsigned)s.sectnum >= (unsigned)numsectors)
                continue;
            if (!moving)
                memset(vertices, 0, sizeof(vertices));
            moving = true;
            NNB_MovingWalls(s.sectnum, stacked, [&](int j) {
                if ((unsigned)j < (unsigned)numwalls)
                    vertices[j >> 3] |= 1u << (j & 7);
            });
        }
    }

    int fraction(int32_t const *pos) const
    {
        if (moving)
        {
            uintptr_t const index = ((uintptr_t)pos - (uintptr_t)wall) / sizeof(wall[0]);
            if (index < (unsigned)numwalls && (vertices[index >> 3] & (1u << (index & 7))) &&
                (pos == &wall[index].x || pos == &wall[index].y))
                return train;
        }
        return world;
    }
};
