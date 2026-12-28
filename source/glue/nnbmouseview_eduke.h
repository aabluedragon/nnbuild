#pragma once

#include "nnbpredictaim.h"
#include "nnbtickinput.h"

// Duke, Fury and RR consume relative mouse movement at the network tick
// rate. Even when the input queue is full the player can still look around.
// Both the queued part of a delayed poll and the next device delta are
// local, so showing them here does not advance the match or send an input.
extern nnb_tickmouse_t g_inputMouse;

static inline bool NNB_DrawLocalMouse(nnb_drawaim_t const &view, bool latest, int ratio, int deadZone,
                                      bool turn, bool underwater, int32_t &yaw, int32_t &pitch)
{
    auto &m = g_inputMouse;
    if (!m.active || (ud.scrollmode && ud.overhead_on))
        return false;

    ControlInfo info{};
    CONTROL_PeekMouse(&info, ratio);
    NNB_FilterMouse(info.mousex, info.mousey, deadZone, ud.config.MouseBias);
    auto const yawFor = [=](int counts) {
        int32_t const a = turn ? NNB_MouseFixed(counts, 32) : 0;
        return underwater ? a - (a >> 3) : a;
    };
    auto const pitchFor = [](int counts) {
        return g_myAimMode ? NNB_MouseFixed(ud.mouseflip ? -counts : counts, 64) : 0;
    };
    int32_t lastPitch = latest ? pitchFor(m.lastY) : 0;
    // At a pitch limit, only the part that reached the view is present in
    // the interpolated pair. Do not bring back the excess on release.
    if ((lastPitch > 0 && view.toPitch >= F16(HORIZ_MAX)) ||
        (lastPitch < 0 && view.toPitch <= F16(HORIZ_MIN)))
        lastPitch = clamp(view.toPitch - view.fromPitch, min(0, lastPitch), max(0, lastPitch));

    NNB_PreviewMouse(view, ratio, latest ? yawFor(m.lastX) : 0, lastPitch,
                     yawFor(m.x + info.mousex), pitchFor(m.y + info.mousey), yaw, pitch);
    // Both the peek and the next poll count raw yaw. Apply the game's
    // underwater turn scale only to the amount held for the next frame.
    double const now = timerGetClockSampleMs();
    bool const finishingTurn = m.turn.remaining > 0. || m.tilt.remaining > 0.;
    if (turn && latest)
        m.turn.draw(now, yaw, NNB_MouseFixed(m.x + info.mousex, 32), underwater ? .875 : 1.);
    else
        m.turn = {};
    if (g_myAimMode && latest)
        m.tilt.drawPitch(now, pitch, F16(HORIZ_MIN), F16(HORIZ_MAX), NNB_MouseFixed(m.y + info.mousey, 64), ud.mouseflip);
    else
        m.tilt = {};

    // A snapshot can skip several rows, including a nonzero sample
    // followed by a zero one. Keep the final fraction of a slow turn
    // live too, so the gap correction only affects position.
    bool const moved = finishingTurn || m.moved || m.lastX || m.lastY || m.x || m.y || info.mousex || info.mousey;
    m.moved = false;
    return moved;
}
