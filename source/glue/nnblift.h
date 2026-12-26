#pragma once

#include "build.h"
#include "viewtrace.h"

// Prediction advances the player against the current simulation floor. The
// renderer then interpolates the world and may replace it with a newer lift
// from the local use action. Applying camera correction in world coordinates
// makes a standing rider trail either surface. Use the rider's actual height
// over the simulation floor, plus the game's own stance/bob, on this frame's
// floor. This is presentation only, never a write to the simulation.
struct nnb_liftview_t
{
    int sectorId = -1;
    int32_t floorZ = 0;
    double movingUntil = -1;

    // Sample before sector interpolation. Compare the plane origin, not the
    // height at the player's x/y, so walking up a static slope isn't a lift.
    void sample(int id)
    {
        if ((unsigned)id >= (unsigned)numsectors)
            id = -1;
        int32_t const z = id >= 0 ? sector[id].floorz : 0;
        if (id < 0 || id != sectorId)
            movingUntil = -1;
        else if (floorZ != z)
            movingUntil = timerGetClockSampleMs() + 250.;
        sectorId = id;
        floorZ = z;
    }

    void place(int id, int32_t eyeZ, int32_t &cameraZ)
    {
        if (id < 0 || id != sectorId)
            return;
        int32_t const drawn = sector[id].floorz;
        double const now = timerGetClockSampleMs();
        // A predicted lift can start before its first confirmed movement.
        // On stopping, cover the rest of the camera's correction (up to
        // 250 ms). Otherwise the old offset reappears at the landing.
        if (floorZ != drawn)
            movingUntil = now + 250.;
        if (now <= movingUntil && movingUntil - now <= 250.)
            cameraZ = int32_t(int64_t(eyeZ) + drawn - floorZ);
        viewtrace_floor(id, drawn, cameraZ);
    }
};
