#pragma once

#include <cmath>
#include <stdint.h>

enum
{
    NNB_STREAM_BUDGET = 15,        // host time spent writing states, in percent
    NNB_STREAM_LOAD_PERCENT = 5,   // client time loading states when already in sync
    NNB_STREAM_LOAD_GAP_MS = 1000, // keep the stream live even after an unusually slow frame
    NNB_STREAM_FRAME_MS = 8,       // yield between blocks of overdue client ticks
    NNB_STREAM_JUMP_TICKS = 8,     // skip to a newer snapshot when this far behind
};

// A burst of confirmed ticks can otherwise start two full speculative
// simulations of the same backlog before the next picture. Count only
// inputs actually received from the host, never our local prediction lead.
static inline bool NNB_StreamCatchingUp(int32_t tick, int32_t hostEnd)
{
    return (int64_t)hostEnd - tick >= NNB_STREAM_JUMP_TICKS / 2;
}

// A lockstep loop also holds back a local jitter buffer. A server that
// leads that buffer by several ticks is not itself a reason to suspend
// prediction. Count only ticks the loop could actually run.
static inline bool NNB_StreamCatchingUp(int32_t tick, int32_t hostEnd, int32_t localEnd, int jitter)
{
    return NNB_StreamCatchingUp(tick, hostEnd) && (int64_t)localEnd - tick - jitter >= NNB_STREAM_JUMP_TICKS / 2;
}

// The server keeps playing during recovery. Measure how much distance
// actually remains after both the simulation and local input have advanced.
// A newer burst of confirmed ticks can reveal a larger initial gap.
struct nnb_catchupprogress_t
{
    int32_t peak = 0, left = 0;
    uint32_t started = 0, updated = 0;
    struct
    {
        int id = -1, done = 0, total = 0;
        uint32_t started = 0;
    } key;

    // Until the first full state arrives we cannot advance the tick
    // counter. Show the real transfer in that interval, not a stuck 0%.
    void transfer(int id, int done, int total, uint32_t now)
    {
        if (!peak || done <= 0 || done >= total)
            key = {};
        else
        {
            if (id != key.id || total != key.total || done < key.done)
                key = { id, 0, total, now };
            key.done = done;
        }
    }

    void observe(int32_t simulated, int32_t made, int32_t received, uint32_t now)
    {
        int32_t const oldest = simulated < made ? simulated : made;
        if (oldest < 0 || (int64_t)received - oldest < NNB_STREAM_JUMP_TICKS)
        {
            *this = {};
            return;
        }
        left = received - oldest;
        if (!peak || now - updated > 1000)
        {
            key = {};
            started = now;
            peak = left;
        }
        if (left > peak)
            peak = left;
        updated = now;
    }

    bool visible(uint32_t now) const
    {
        return left && now - started >= 300 && now - updated <= 1000;
    }
};

// Check after at least one tick. Replay is rebuilding a previously shown
// state. Drawing midway through it would show the world going backwards.
static inline bool NNB_StreamFrameDue(double elapsedMs, bool replaying)
{
    return !replaying && elapsedMs >= NNB_STREAM_FRAME_MS;
}

static inline double NNB_StreamBudgetGap(double costMs, int percent)
{
    double const gap = costMs * 100.0 / percent;
    return gap < NNB_STREAM_LOAD_GAP_MS ? gap : (double)NNB_STREAM_LOAD_GAP_MS;
}

// Advance one scheduled snapshot when a check for a tick the host has
// not yet covered differs. Charge the saved time to later rounds. A slow
// host still writes at least once per second, and cannot advance another
// state until the previous one is paid for. Times are unsigned across wrap.
struct nnb_streamwrite_t
{
    uint32_t lastMs, earlyMs, seenDiffs;
    int32_t tick;
    bool started;

    bool due(uint32_t now, uint32_t period, uint32_t budget, uint32_t diffs, int32_t diffTick) const
    {
        if (!started)
            return true;
        uint32_t const elapsed = now - lastMs;
        if (elapsed < period)
            return false;
        return elapsed >= budget + earlyMs || elapsed >= NNB_STREAM_LOAD_GAP_MS
            || (!earlyMs && diffs != seenDiffs && diffTick >= tick);
    }

    void wrote(uint32_t now, uint32_t budget, uint32_t diffs, int32_t nextTick)
    {
        uint32_t const elapsed = now - lastMs;
        uint32_t const cost = budget + earlyMs;
        earlyMs = started && elapsed < cost ? cost - elapsed : 0;
        // Count from when it was due. At 30 ticks/s always counting from
        // the actual tick would turn ten states per second into nine.
        lastMs = started && elapsed >= cost && elapsed - cost < cost ? lastMs + cost : now;
        started = true;
        seenDiffs = diffs;
        tick = nextTick;
    }
};

// Average the effective interval, so a single long load cannot build up
// several seconds of debt. Age the estimate by elapsed time. At the normal
// 10 Hz this keeps the previous 80/20 weighting. After a slow join or mode
// change the next ordinary load quickly restores the usual rate.
static inline double NNB_StreamNextLoadGap(double previous, uint32_t lastMs, uint32_t now, double costMs)
{
    double const sample = NNB_StreamBudgetGap(costMs, NNB_STREAM_LOAD_PERCENT);
    uint32_t const elapsed = now - lastMs;
    if (!lastMs || elapsed >= 3 * NNB_STREAM_LOAD_GAP_MS)
        return sample;
    double const keep = elapsed <= 100 ? 0.8 : std::pow(0.8, elapsed / 100.0);
    return previous * keep + sample * (1.0 - keep);
}

// Browser event processing and snapshot loads take a different amount of
// time each frame. Polling the clock after that work makes the camera take
// alternating long and short steps even at a steady refresh rate. Use the
// browser's timestamp throughout that picture. A late animation callback
// may already be 20 ms old when it runs. Switching to real time mid-frame
// or when a 25 ms wait expires just before a 30 Hz refresh steals time
// from the next picture.
struct nnb_browserclock_t
{
    double stamp = 0.;
    uint64_t received = 0;

    uint64_t sample(uint64_t now, uint64_t last, uint64_t rate, double frameMs)
    {
        double const frame = frameMs * (rate / 1000.);
        double const wait = rate / 40.;  // sdlayer_webWait, 25 ms
        if (!(frame > 0 && frame <= now) || now < last || now < received || now - frame >= rate / 10.)
        {
            *this = {};
            return now;
        }
        if (stamp != frameMs)
        {
            // A stale first sample can be left over from a suspended
            // tab. Remember it so even a late next callback can resume
            // the display clock when the timestamp actually advances.
            bool const advancing = stamp > 0. && frameMs > stamp;
            received = now;
            stamp = frameMs;
            if (!advancing && now - frame >= wait)
                return now;
        }
        // After a timeout keep the simulation ticking from the last
        // picture. Charging the full wait all at once would advance
        // past the next frame's timestamp and freeze the view there.
        double const sample = frame + std::fmax(0., double(now - received) - wait);
        return sample > last ? (uint64_t)sample : last;
    }
};

// An async client's input ticks and interpolated view use the same clock.
// Spread ordinary lead adjustments over 3/4 second. Never jump that
// clock on a delayed lead report: a fresh report after the adjustment
// can correct any remaining error. The input ring already accounts for
// ticks the host completed while the client was behind.
struct nnb_clockslew_t
{
    int64_t change = 0, applied = 0, elapsed = 0, duration = 0;

    void start(int64_t delta, int64_t rate)
    {
        int64_t const target = change - applied + delta;
        int64_t const limit = rate / 5;
        change = target < -limit ? -limit : target > limit ? limit : target;
        applied = elapsed = 0;
        // A positive correction slows the clock, a negative one speeds
        // it up. Keep the rate between 7/8 and 6/5 of real time.
        int64_t const span = change > 0 ? change * 8 : -change * 5;
        duration = span > rate * 3 / 4 ? span : rate * 3 / 4;
    }

    int64_t advance(int64_t dt)
    {
        if (!change || dt <= 0)
            return 0;
        if (dt >= duration - elapsed)
        {
            int64_t const remaining = change - applied;
            *this = {};
            return remaining;
        }
        // Divide the accumulated time. A poll can be only one timer
        // unit after the last, too small to pay a correction by itself.
        elapsed += dt;
        int64_t const target = change * elapsed / duration;
        int64_t const step = target - applied;
        applied = target;
        return step;
    }
};
