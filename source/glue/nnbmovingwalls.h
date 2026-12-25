#pragma once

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

// Spawn points belong to the sector, even before anyone occupies a slot.
// In particular a dedicated server starts moving the car with no players.
template <typename Start, size_t N>
static inline void NNB_MoveTrainSpawns(Start (&points)[N], int count, int16_t Start::*sectorId,
                                        int sect, int dx, int dy)
{
    for (int i = 0; i < count && i < (int)N; ++i)
        if (points[i].*sectorId == sect)
        {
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
