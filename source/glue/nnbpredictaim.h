#pragma once

#include "nnbpredict.h"
#include "nnbasync.h"
#include "nnbtickinput.h"

// Keep a corrected interpolation pair continuous on screen. Compare the same
// simulation instant on each course, leaving newly sampled aim at full speed.
struct nnb_drawaim_t
{
    int32_t tick = -1;
    int32_t fromYaw = 0, toYaw = 0, fromPitch = 0, toPitch = 0;
    nnb_predictease_t ease{};
};

// A scripted look offset that is only present in the authoritative
// player. Interpolate one normal step in a tick. If several arrived
// together, give them the time they need instead of speeding up the turn.
struct nnb_scriptedlook_t
{
    int32_t from = 0, to = 0;
    double startMs = 0., frameMs = -1., duration = 0.;

    int32_t draw(int32_t target, double now, double tickMs, int32_t maxStep)
    {
        if (frameMs < 0. || now < frameMs || now - frameMs > 150.)
        {
            from = to = target;
            startMs = now;
            duration = 0.;
        }
        frameMs = now;
        double const elapsed = now - startMs;
        int32_t const current = elapsed >= duration ? to
            : from + (int32_t)(((double)to - from) * elapsed / duration);
        if (target != to)
        {
            from = current;
            to = target;
            startMs = now;
            duration = tickMs * fmax(1., fabs((double)to - from) / maxStep);
        }
        return current;
    }
};

// Show mouse motion through this frame, including counts waiting for the
// next input tick. The picture already includes a fraction of the last
// sample. Remove just that fraction, leaving keyboard and scripted turns
// interpolated. The two arcs can wrap differently at a half turn.
static inline void NNB_PreviewMouse(nnb_drawaim_t const &view, int ratio,
                                    int32_t lastYaw, int32_t lastPitch, int32_t nextYaw, int32_t nextPitch,
                                    int32_t &yaw, int32_t &pitch)
{
    int32_t const turn = NNB_AimDifference(view.toYaw, view.fromYaw);
    int32_t const without = NNB_AimDifference(turn, lastYaw);
    int32_t const shown = NNB_AimFraction(turn, ratio) - NNB_AimFraction(without, ratio);
    yaw += NNB_AimDifference((uint32_t)lastYaw + (uint32_t)nextYaw, shown);
    int32_t const tilt = view.toPitch - view.fromPitch;
    pitch += lastPitch + nextPitch - (NNB_AimFraction(tilt, ratio) - NNB_AimFraction(tilt - lastPitch, ratio));
}

static inline void NNB_PredictDrawAim(nnb_drawaim_t &v, int32_t tick, double now, int ratio,
                                      int32_t fromYaw, int32_t toYaw, int32_t fromPitch, int32_t toPitch,
                                      int32_t &yaw, int32_t &pitch, nnb_asyncaim_t aim = {})
{
    // Keep an outstanding input visible through both stages of recovery:
    // while no prediction row can hold it, and while only the last row does.
    int32_t const dy = NNB_AimDifference(aim.pending[0], 0);
    int32_t const cy = NNB_AimDifference(aim.carried[0], 0);
    if (dy || cy)
    {
        int32_t const oldTurn = NNB_AimFraction(NNB_AimDifference(toYaw, fromYaw), ratio);
        fromYaw += dy + cy;
        toYaw += dy;
        // A carried turn can cross a half-circle even when the new sample
        // is small. Interpolate each wrapped arc before taking the difference.
        int32_t const newTurn = NNB_AimFraction(NNB_AimDifference(toYaw, fromYaw), ratio);
        yaw += NNB_AimDifference(dy + cy + newTurn, oldTurn);
    }
    if (llabs((int64_t)aim.pending[1]) <= (512 << 16) && llabs((int64_t)aim.carried[1]) <= (512 << 16))
    {
        int32_t const oldPitch = NNB_AimFraction(toPitch - fromPitch, ratio);
        fromPitch += aim.pending[1] + aim.carried[1];
        toPitch += aim.pending[1];
        pitch += aim.pending[1] + aim.carried[1] + NNB_AimFraction(toPitch - fromPitch, ratio) - oldPitch;
    }

    int32_t change[3]{}, zero[3]{}, unused = 0;
    double const elapsed = now - v.ease.lastMs;
    if (v.tick < 0 || elapsed < 0 || elapsed > 150)
        NNB_PredictEaseStop(&v.ease);
    else if (tick == v.tick)
    {
        int32_t const oldTurn = NNB_AimFraction(NNB_AimDifference(v.toYaw, v.fromYaw), ratio);
        int32_t const newTurn = NNB_AimFraction(NNB_AimDifference(toYaw, fromYaw), ratio);
        change[0] = NNB_AimDifference(NNB_AimDifference(v.fromYaw, fromYaw) + oldTurn, newTurn);
        change[1] = v.fromPitch - fromPitch + NNB_AimFraction((v.toPitch - v.fromPitch) - (toPitch - fromPitch), ratio);
    }
    else if ((int64_t)tick == (int64_t)v.tick + 1)
    {
        change[0] = NNB_AimDifference(v.toYaw, fromYaw);
        change[1] = v.toPitch - fromPitch;
    }
    else
        NNB_PredictEaseStop(&v.ease);

    NNB_PredictEase(&v.ease, now, change, zero, 512 << 16, 1, &yaw, &pitch, &unused);
    v.tick = tick;
    v.fromYaw = fromYaw;
    v.toYaw = toYaw;
    v.fromPitch = fromPitch;
    v.toPitch = toPitch;
}

// Some games add mouse input between ticks, then rebase that live angle on
// prediction. Only the part of the rebase the input cannot explain is eased.
struct nnb_liveaim_t
{
    nnb_drawaim_t view{};
    nnb_mouseturn_t mouse{}, tilt{};
    int32_t yawTravel = 0, pitchTravel = 0;
};

static inline void NNB_PredictAimInput(nnb_liveaim_t &v, int32_t yawBefore, int32_t yawAfter,
                                      int32_t pitchBefore, int32_t pitchAfter)
{
    if (v.view.tick >= 0)
    {
        v.yawTravel = NNB_AimDifference(v.yawTravel + NNB_AimDifference(yawAfter, yawBefore), 0);
        v.pitchTravel += pitchAfter - pitchBefore;
    }
}

static inline void NNB_PredictLiveAim(nnb_liveaim_t &v, double now, int32_t &yaw, int32_t &pitch)
{
    int32_t const tick = v.view.tick == INT32_MAX ? 0 : v.view.tick + 1;
    NNB_PredictDrawAim(v.view, tick, now, 65536, NNB_AimDifference(yaw, v.yawTravel), yaw,
                       pitch - v.pitchTravel, pitch, yaw, pitch);
    v.mouse.draw(now, yaw);
    v.yawTravel = v.pitchTravel = 0;
}
