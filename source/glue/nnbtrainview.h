#pragma once

#include "nnbmovingwalls.h"
#include "nnbpredictaim.h"

// SE 6, 14 and 30 move the whole sector after player input runs. The local walking
// predictor advances only the rider. Replaying a walk from the next server
// tick therefore shifts it by the train's entire step, even at rest. Keep
// each prediction relative to the car. During drawing the walls have
// already been interpolated by the engine.
struct nnb_trainview_t : nnb_carframe_t
{
    int sectorId = -1, heading = 0;
    vec2_t pivot{};

    static nnb_trainview_t capture(int sect)
    {
        nnb_trainview_t car{};
        auto const frame = NNB_TrainFrame(sect);
        if (!frame.valid())
            return car;
        static_cast<nnb_carframe_t &>(car) = frame;
        car.sectorId = sect;
        auto const &s = sprite[sector[sect].hitag];
        car.pivot = frame.start;
        if (s.lotag != SE_30_TWO_WAY_TRAIN)
        {
            car.pivot = { s.x, s.y };
            car.heading = s.ang;
        }
        return car;
    }

    void align(nnb_predictview_t &before, nnb_trainview_t const &after, nnb_drawaim_t *aim,
               bool keepOrigin = false) const
    {
        if (!valid() || wallId != after.wallId || sectorId != after.sectorId)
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
        if (sectorId == sect)
            place(pos, ang);
    }
};

// A burst of delayed packets can replace multiple ticks of train travel
// in one picture. Measure camera corrections in the car as well. A bridge
// from the previous *world* position could leave a rider outside the car
// for the entire correction, even with no walking input.
struct nnb_traingap_t
{
    nnb_carframe_t previous{};

    void carry(nnb_drawgap_t &gap, int sect)
    {
        auto const old = previous;
        previous = NNB_TrainFrame(sect);
        if (gap.tick < 0 || !old.valid() || !previous.valid() || old.wallId != previous.wallId)
            return;

        auto move = [&](int32_t *p, fix16_t *ang) {
            vec3_t pos{p[0], p[1], 0};
            old.place(pos, ang);
            p[0] = pos.x;
            p[1] = pos.y;
        };
        fix16_t turn = 0;
        move(gap.last, &turn);
        move(gap.previous, nullptr);
        if (turn)
        {
            // Walking steps on either side of a train rotation are in
            // different frames. Do not bend the walk by the car's turn.
            gap.arc = {};
            gap.last[3] = ((uint32_t)gap.last[3] + turn) & 0x7ffffff;
            double const angle = turn * (M_PI / (1024. * 65536.));
            double const c = cos(angle), s = sin(angle);
            double const vx = gap.vx;
            gap.vx = vx * c - gap.vy * s;
            gap.vy = vx * s + gap.vy * c;
            if (gap.duration > 0)
            {
                double const x = gap.offset[0], y = gap.offset[1];
                gap.offset[0] = (int32_t)round(x * c - y * s);
                gap.offset[1] = (int32_t)round(x * s + y * c);
            }
        }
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
