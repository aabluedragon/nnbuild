#pragma once

#include <stdint.h>
#include <cmath>

// Freeze the size of the client's input batch at entry. The local input
// clock advances independently of simulation. A slow world tick must not
// leave the next picture several inputs behind, and polling devices must
// not keep extending the batch. After a suspension only the current sample
// is known. The host already has stand-ins for the intervening ticks.
struct nnb_inputbatch_t
{
    int rows;
    bool restart;

    // A held key or stick integrates up to the device poll, which can be
    // partway into the next input tick. Leave that part in the live view
    // until its row is due. Discrete mouse events are never held back.
    int32_t remainder(int32_t integrated, int64_t overdue16, int step) const
    {
        int64_t const period = (int64_t)step * 65536;
        if (restart || rows <= 0 || overdue16 <= 0 || period <= 0)
            return 0;
        int64_t const extra = overdue16 - (rows - 1) * period;
        // A device poll can cross the next deadline after the batch
        // size was frozen. Leave even a whole extra tick for that poll,
        // instead of charging it to the last row of the previous batch.
        if (extra <= 0 || overdue16 > INT32_MAX)
            return 0;
        return (int32_t)(integrated * extra / (overdue16 + period));
    }
};

static inline nnb_inputbatch_t NNB_InputBatch(uint32_t now, uint32_t next, int step, int rate)
{
    int32_t const overdue = (int32_t)(now - next);
    if (overdue < 0)
        return { 0, false };
    if (overdue > rate / 4)
        return { 1, true };
    return { 1 + overdue / step, false };
}

// Check once more after preparing the view. Polling input and predicting
// effects can take longer than a tick. The last batch advances the local
// pose only. Service the world after presenting it, so a slow simulation
// cannot make this check fall behind again. Subtract the clocks before
// truncating them (their fractions need not match).
template <typename Clock, typename Predict>
static inline bool NNB_RefreshViewInput(Clock const &now, Clock const &last, int step, Predict predict)
{
    if ((int32_t)(now - last) < step)
        return false;
    predict();
    return true;
}

static inline int32_t NNB_AimDifference(int32_t a, int32_t b)
{
    return (int32_t)(((uint32_t)a - (uint32_t)b + (1024u << 16)) & ((2048u << 16) - 1)) - (1024 << 16);
}

static inline int32_t NNB_AimFraction(int32_t delta, int ratio)
{
    return (int32_t)(((int64_t)delta * ratio) >> 16);
}

// A live view sees whole mouse reports. Each picture may get several,
// one or none at all. Spread a sustained turn across the pictures while
// showing the first report, reversals and flicks immediately. This only
// affects the local view. Track the two axes independently so a vertical
// adjustment doesn't interrupt a horizontal sweep.
struct nnb_mouseturn_t
{
    int64_t taken = 0;
    double lastMs = -1., motionMs = -1.;
    double lastDelta = 0., lastGap = 0., period = 0., holdLimit = normalLimit;
    double speed = 0., drawSpeed = 0., tailMs = 0., remaining = 0.;

    void add(int32_t motion) { taken += motion; }

    int32_t hold(double now, int32_t preview = 0, double scale = 1.)
    {
        // A peek becomes part of a later poll. Count it once, even when
        // several polls (or none) happen before the next picture.
        double const delta = double(taken + preview);
        taken = -int64_t(preview);
        double const dt = now - lastMs;
        double const gap = now - motionMs;
        lastMs = now;

        // A missed refresh can still be part of the same sweep. Flush on
        // a clock discontinuity, long stall, idle mouse or reversal.
        if (lastDelta && (dt < 0. || dt > 64. || gap > responseMs || delta * lastDelta < 0.))
            resetSweep();

        if (delta)
        {
            if (lastDelta && (speed || gap >= .5))
                report(std::fabs(delta), gap, dt);
            motionMs = now;
            lastDelta = delta;
        }

        // Between reports, consume only travel the mouse already made.
        // Changes to the view never affect the next poll or a shot.
        if (remaining > 0.)
        {
            // When the hand slows down the last count can run out
            // early. If there is time for another picture, slow down
            // with it. Never extend the deadline for a stopped mouse.
            if (!delta && remaining <= drawSpeed * dt && dt < period && tailMs > fastTailMs && gap < tailMs)
            {
                // A late frame can be longer than the time left. Spend
                // most of the count now but keep a fraction for a short
                // frame that can still arrive before the deadline.
                double const left = tailMs - gap;
                drawSpeed = remaining / std::fmax(left, dt + left / 8.);
            }
            remaining = std::fmax(0., std::fmin(holdLimit, remaining - drawSpeed * dt));
            return (int32_t)(std::copysign(remaining, lastDelta) * scale);
        }
        return 0;
    }

    void draw(double now, int32_t &angle, int32_t preview = 0, double scale = 1.)
    {
        int32_t const held = hold(now, preview, scale);
        if (held)
            angle = ((uint32_t)angle - held) & ((2048u << 16) - 1);
    }

    // Pitch can't wrap. Discard excess travel at the stop so that a
    // continued push into the limit cannot move the view back off it.
    void drawPitch(double now, int32_t &pitch, int32_t low, int32_t high, int32_t preview = 0, bool invert = false)
    {
        if (pitch <= low || pitch >= high)
            *this = {};
        else
            pitch -= hold(now, preview, invert ? -1. : 1.);
    }

private:
    static constexpr double normalLimit = 4 << 16;  // 0.7 degrees
    static constexpr double fastTailMs = 18.;
    static constexpr double responseMs = 120.;

    void resetSweep()
    {
        lastDelta = lastGap = period = speed = drawSpeed = tailMs = remaining = 0.;
        holdLimit = normalLimit;
    }

    void report(double amount, double gap, double dt)
    {
        // One mouse count every 35 ms spans five pictures at 144 Hz.
        // Measure the rate between nonzero samples. Start with the smaller
        // of the first two so a sudden flick still exceeds the threshold below.
        double const previous = std::fabs(lastDelta);
        period = period ? period + (gap - period) / 4. : gap;
        if (!speed)
            speed = std::fmin(amount, previous) / gap;

        // With mouse smoothing, a large report can alternate with only
        // the previous poll's half-step. A batch that fits the variation
        // already seen on this sweep is not a flick. Check before widening
        // the allowance so a sudden flick still goes straight through.
        if (amount > holdLimit && amount > std::fmax(1.6 * normalLimit, 2.5 * std::fmax(previous, speed * gap)))
        {
            resetSweep();  // flick
            return;
        }

        // At 145 degrees/s a 125 Hz mouse delivers about 6.6 Build
        // units at once. A fixed four-unit cap forces a jump followed
        // by a short frame. Measure the variation in delivered travel,
        // discounting changes in frame length. An empty frame needs
        // coverage for a whole report. Allow at least 5 ms at speed.
        double const extraTime = lastGap ? gap - lastGap : 0.;
        double const spread = gap > dt ? std::fmax(previous, amount)
                                       : std::fabs(amount - previous - speed * extraTime);
        double const step = std::fmax(spread, 5. * speed);
        // Keep room for acceleration above the target reserve. Let
        // the peak decay between batches instead of clipping the next
        // frame back to the normal limit as soon as its input is small.
        double const allowance = step > normalLimit ? std::fmin(32 << 16, 2. * step) : normalLimit;
        holdLimit = std::fmax(allowance, holdLimit * (1. - gap / 700.));
        double const reserve = std::fmin(.55 * holdLimit, speed * (7. + 1.125 * std::fmax(0., period - dt)));
        double const error = remaining + amount - speed * dt - reserve;

        // Adapt quickly if the hand changes speed. At high refresh rates
        // a pair of frames can fit between device reports. Don't restart
        // the speed estimate on just the previous poll's half-steps.
        double const span = lastGap + gap;
        double const travel = previous + amount;
        if (lastGap >= .5 && gap >= .5 && span >= fastTailMs &&
            (speed * span > 2. * travel || travel > 2. * speed * span))
        {
            speed = travel / span;
            period = span * .5;
        }
        lastGap = gap;

        // Set the deadline at report time. Slowdowns can make the latest
        // interval longer than the average. At close to one count per
        // poll the device can skip a whole report (e.g. 57 counts/s at
        // 60 Hz). Allow for that gap on slow turns up to two 18 ms polls.
        remaining += amount;
        tailMs = std::fmax(fastTailMs, std::fmin(100., 1.5 * std::fmax(period, gap)));
        double response = responseMs;
        if (speed * fastTailMs <= normalLimit)
        {
            tailMs = std::fmax(tailMs, 2. * std::fmin(period, fastTailMs));
            drawSpeed = speed + error / response;
        }
        else
        {
            // A fast turn can hit either end of the buffer long before
            // the slow-count estimate catches up. Track changes over a
            // few frames, damping the effect of individual large reports.
            // Bound that interval too. Four frames at 60 Hz would take
            // longer than the buffer can cover when the hand slows down.
            response = std::fmax(tailMs, std::fmin(4. * dt, 2. * fastTailMs));
            if (!drawSpeed)
                drawSpeed = speed;
            double const target = speed + error / response;
            drawSpeed += .75 * (target - drawSpeed) * (gap / response);
        }
        drawSpeed = std::fmax(drawSpeed, remaining / (dt + tailMs));
        speed += (amount - gap * speed) / response;
    }
};

// A fixed-rate control poll has already integrated a full step of key
// and stick motion into the local input. Interpolate just that step in
// the view, leaving relative mouse deltas visible in full. No part of
// the interpolated result goes back to movement or to the network.
struct nnb_pollaim_t
{
    int32_t yaw = 0, pitch = 0;
    bool active = false;
    nnb_mouseturn_t mouse{}, tilt{};

    void draw(int ratio, int32_t mouseYaw, int32_t &angle, int32_t &horizon) const
    {
        if (!active)
            return;
        angle = ((uint32_t)angle + mouseYaw - NNB_AimFraction(yaw, 65536 - ratio)) & ((2048u << 16) - 1);
        horizon -= NNB_AimFraction(pitch, 65536 - ratio);
    }
};

// For protocols carrying an absolute heading, take this tick's part of
// the arc without changing the live view. The final row gets the endpoint.
static inline int32_t NNB_NextInputAngle(int32_t from, int32_t to, int rows, int64_t overdue16 = 0, int step = 0)
{
    if (rows <= 0 || (rows == 1 && !overdue16))
        return to;
    auto const delta = NNB_AimDifference(to, from);
    int32_t const extra = nnb_inputbatch_t{ rows, false }.remainder(delta, overdue16, step);
    return ((uint32_t)from + (delta - extra) / rows) & ((2048u << 16) - 1);
}

// An absolute-angle protocol moves relative to the preceding local
// packet. A delayed host can have replaced that row with an older pose.
// View-only polls move the endpoint, but only sending an input advances
// the start. A scripted change (teleport, ladder, respawn) reanchors it.
struct nnb_packetheading_t
{
    int32_t from = 0, live = -1;

    void observe(int32_t before, int32_t after)
    {
        if (before != live)
            from = before;
        live = after;
    }

    int32_t take(int rows, int64_t overdue16, int step)
    {
        from = NNB_NextInputAngle(from, live, rows, overdue16, step);
        return from;
    }
};

// A 120 Hz device poll can already have integrated acceleration and turns
// in world coordinates. Retain one quarter second of those velocities for
// lower-rate network ticks, discarding the history on a clock discontinuity.
struct nnb_velocityhistory_t
{
    struct Sample { int32_t x, y; };
    Sample samples[32]{};
    uint32_t last = 0, count = 0;

    void add(uint32_t tick, int32_t x, int32_t y)
    {
        if (tick != last + 1)
            count = 0;
        last = tick;
        if (count < 32)
            ++count;
        samples[tick & 31] = { x, y };
    }

    bool read(uint32_t tick, int32_t &x, int32_t &y) const
    {
        if (last - tick >= count)
            return false;
        x = samples[tick & 31].x;
        y = samples[tick & 31].y;
        return true;
    }

    // When the clock resumes between deadlines, part of the current
    // turn is already integrated. Finish just that interval. A fresh
    // clock (or a missed deadline) starts with one ordinary input tick.
    int pollsUntil(uint32_t next, int period) const
    {
        uint32_t const remaining = next - last;
        return count && remaining && remaining < (uint32_t)period ? (int)remaining : period;
    }
};

// Scaled device input reaches +/-131071. Converting that to 16.16 before
// dividing overflows at 32768 and can make a fast mouse turn go backwards.
static inline int32_t NNB_ScaleInput(int32_t value, int numerator, int denominator)
{
    int64_t const product = (int64_t)value * numerator;
    int64_t const scaled = (product + (product < 0 ? -denominator / 2 : denominator / 2)) / denominator;
    return scaled > INT32_MAX ? INT32_MAX : scaled < INT32_MIN ? INT32_MIN : (int32_t)scaled;
}

static inline int32_t NNB_MouseFixed(int32_t counts, int divisor)
{
    return NNB_ScaleInput(counts, 65536, divisor);
}

// Mouse settings must give identical deltas when previewing a frame and
// when actually taking the input. All values here are scaled device counts.
static inline void NNB_FilterMouse(int32_t &x, int32_t &y, int deadZone, int bias)
{
    if (deadZone > 0)
    {
        auto trim = [deadZone](int v) { return v > deadZone ? v - deadZone : v < -deadZone ? v + deadZone : 0; };
        x = trim(x);
        y = trim(y);
    }
    if (bias > 1)
    {
        if ((x < 0 ? -x : x) > (y < 0 ? -y : y))
            y /= bias;
        else
            x /= bias;
    }
}

// Keep the signed remainder in the live view until the last due tick.
static inline int32_t NNB_TakeInputShare(int32_t &pending, int due)
{
    int32_t const share = due > 1 ? pending / due : pending;
    pending -= share;
    return share;
}

// Blood and Shadow Warrior integrate aim between ticks. A long prediction
// pass after the first poll can otherwise present an old view followed by
// a whole frame of turning in just a few milliseconds.
struct nnb_liveinputclock_t
{
    double lastMs = -1.;
    int32_t phase16 = 0;
    bool heldTurn = false, discreteTurn = false;

    void observeTurn(bool held, bool discrete)
    {
        heldTurn = held;
        discreteTurn |= discrete;
    }

    // A view poll between network samples can also have contributed
    // a mouse delta. Send it in full even if the last poll was keys only.
    bool takeHeldTurn()
    {
        bool const continuous = heldTurn && !discreteTurn;
        heldTurn = discreteTurn = false;
        return continuous;
    }

    double sample(double now, double resumeMs = 0.)
    {
        double const elapsed = lastMs >= 0. && now > lastMs ? now - lastMs : 0.;
        lastMs = now;
        // A suspended client resumes at a fresh input tick. The current
        // key or stick position says nothing about the time it was away.
        if (resumeMs > 0. && elapsed > 250.)
            return resumeMs;
        return elapsed;
    }

    // A held turn can be partway through an input interval when the
    // application stops running. Finish that interval on resume. Include
    // any time the device poll itself took after the clock was rebased.
    // A negative offset is a poll before the next deadline, as in Blood.
    double sampleClient(double now, int64_t overdue16, int step, int rate)
    {
        int32_t const period = step * 65536;
        if (overdue16 / 65536 > rate / 4 || overdue16 < -period)
            overdue16 = 0; // the deadline and the poll restart together
        int64_t const remaining = period - phase16 + (overdue16 > 0 ? overdue16 : 0);
        phase16 = (int32_t)((overdue16 + period) % period);
        return sample(now, remaining * 1000. / (rate * 65536.));
    }

    bool refreshDue(double now) const { return lastMs >= 0. && now - lastMs > 1.; }
};

// Duke, Fury and RR read the mouse once per network tick. After a delayed
// frame the first poll returns all the motion since the last picture. Share
// that motion across the ticks already due, leaving held keys and stick
// positions at their normal per-tick strength. A fresh poll can contribute
// additional motion while the game is catching up.
struct nnb_tickmouse_t
{
    uint32_t next = 0;
    int32_t x = 0, y = 0;
    int32_t lastX = 0, lastY = 0;
    bool active = false, moved = false;
    nnb_mouseturn_t turn{}, tilt{};

    template <typename Clock>
    void sample(int32_t &mouseX, int32_t &mouseY, Clock const &last, Clock const &now, uint32_t step)
    {
        // Subtract before dropping the fractional ticks, just as the
        // input loop does. Otherwise a single due row can get only half
        // the mouse movement when the next row is almost due.
        int32_t const elapsed = (int32_t)(now - last);
        uint32_t const clock = (uint32_t)last;
        // A long frame can advance the input clock between two portions.
        // The outstanding counts still belong to this player. Only a
        // clock rewind (e.g. another level) starts a new sequence.
        if ((int32_t)(clock - next) < 0 || elapsed < (int32_t)step)
        {
            x = y = 0;
            turn = {};
            tilt = {};
        }
        next = clock + step;
        int const due = elapsed > 0 ? (int)(elapsed / step) : 1;
        forAxis(mouseX, x, due);
        forAxis(mouseY, y, due);
        lastX = mouseX;
        lastY = mouseY;
        turn.add(NNB_MouseFixed(mouseX, 32));
        tilt.add(NNB_MouseFixed(mouseY, 64));
        moved |= mouseX != 0 || mouseY != 0;
        active = true;
    }

private:
    static void forAxis(int32_t &delta, int32_t &pending, int due)
    {
        // Scaled mouse input is clamped by CONTROL_GetInput. Retain the
        // integer remainder until the last tick, including negative motion.
        pending += delta;
        delta = NNB_TakeInputShare(pending, due);
    }
};
