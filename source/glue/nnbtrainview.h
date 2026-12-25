#pragma once

#include "nnbmovingwalls.h"
#include "nnbpredictaim.h"

// SE 6, 14 and 30 move the whole sector after player input runs. The local walking
// predictor advances only the rider. Replaying a walk from the next server
// tick therefore shifts it by the train's entire step, even at rest. Keep
// each prediction relative to the car. During drawing the walls have
// already been interpolated by the engine.
struct nnb_trainview_t
{
    int sectorId = -1, wallId = -1, farId = -1, heading = 0;
    vec2_t pivot{}, start{}, edge{};

    static nnb_trainview_t capture(int sect)
    {
        int const i = NNB_TrainInSector(sect);
        if (i < 0)
            return {};
        int const first = sector[sect].wallptr, end = first + sector[sect].wallnum;
        if (first < 0 || first >= end || end > numwalls)
            return {};
        auto const &s = sprite[i];
        nnb_trainview_t car;
        car.sectorId = sect;
        car.wallId = first;
        car.start = { wall[first].x, wall[first].y };
        car.pivot = car.start;
        if (s.lotag == SE_30_TWO_WAY_TRAIN)
            return car;
        car.pivot = { s.x, s.y };
        car.heading = s.ang;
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
        return car;
    }

    void align(nnb_predictview_t &before, nnb_trainview_t const &after, nnb_drawaim_t *aim,
               bool keepOrigin = false) const
    {
        if (wallId < 0 || wallId != after.wallId || sectorId != after.sectorId)
            return;
        int const turn = (after.heading - heading) & 2047;
        auto carry = [&](int32_t *p) {
            vec2_t point{ p[0], p[1] };
            if (turn)
                rotatepoint(pivot, point, turn, &point);
            p[0] = point.x + after.pivot.x - pivot.x;
            p[1] = point.y + after.pivot.y - pivot.y;
        };
        if (!keepOrigin)
            carry(before.from);
        carry(before.to);
        if (turn && aim)
        {
            aim->fromYaw = ((uint32_t)aim->fromYaw + (turn << 16)) & 0x7ffffff;
            aim->toYaw = ((uint32_t)aim->toYaw + (turn << 16)) & 0x7ffffff;
        }
    }

    void draw(int sect, vec3_t &pos, fix16_t *ang) const
    {
        if (sectorId != sect || (unsigned)wallId >= (unsigned)numwalls)
            return;
        auto const &a = wall[wallId];
        if ((unsigned)farId < (unsigned)numwalls)
        {
            double const u = (double)wall[farId].x - a.x, v = (double)wall[farId].y - a.y;
            if (u != edge.x || v != edge.y)
            {
                // Use the rendered chord, including the slight shortening
                // from linear interpolation in a bend. Positions are local
                // to the car, so a held turn still responds immediately.
                double const denom = (double)edge.x * edge.x + (double)edge.y * edge.y;
                double const c = (edge.x * u + edge.y * v) / denom;
                double const s = (edge.x * v - edge.y * u) / denom;
                double const x = (double)pos.x - start.x, y = (double)pos.y - start.y;
                pos.x = a.x + (int32_t)round(c * x - s * y);
                pos.y = a.y + (int32_t)round(s * x + c * y);
                if (ang)
                    *ang += (int32_t)round(atan2(s, c) * (1024. * 65536. / M_PI));
                return;
            }
        }
        pos.x += a.x - start.x;
        pos.y += a.y - start.y;
    }
};

// Draw a local third-person body on the same car and heading as the
// camera. Keep the angular difference in 16.16 until the very last step.
template <typename Sprite>
static inline void NNB_DrawLocalBody(Sprite &body, vec3_t const &from, vec3_t const &to, int sect,
                                     fix16_t oldYaw, fix16_t yaw, int ratio, nnb_trainview_t const &car,
                                     bool turnWithCar)
{
    vec3_t pos{ from.x + mulscale16(to.x - from.x, ratio),
                from.y + mulscale16(to.y - from.y, ratio),
                from.z + mulscale16(to.z - from.z, ratio) };
    fix16_t angle = oldYaw + NNB_AimFraction(NNB_AimDifference(yaw, oldYaw), ratio);
    car.draw(sect, pos, turnWithCar ? &angle : nullptr);
    body.x = pos.x;
    body.y = pos.y;
    body.z = pos.z + (40 << 8);
    body.ang = fix16_to_int(angle) & 2047;
    body.sectnum = sect;
}
