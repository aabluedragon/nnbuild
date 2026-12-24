#pragma once

#include <stdint.h>
#include <stdlib.h>

// Presentation events shared by all the games. The low 24 bits of a
// key are the game's own (a sound number, tile or weapon callback).
enum
{
    NNB_ZP_SHOWN = 512,
    NNB_ZP_NEAR = 8,
    NNB_ZP_LATE = 3,
    NNB_ZP_SHOT  = 1 << 24,
    NNB_ZP_SOUND = 2 << 24,
    NNB_ZP_PUFF  = 3 << 24,
    NNB_ZP_BLOOD = 4 << 24,
    NNB_ZP_FLASH = 5 << 24,
};

struct nnb_zpshown_t
{
    int32_t tick;        // most recent prediction (-1 for an empty slot)
    int32_t key;
    int32_t match;       // tick actually played (-1 until confirmed)
    uint32_t pass, run;  // last prediction pass and match execution
    int32_t first;       // original preview tick, even after retiming
    int32_t press;       // originating trigger input, if known
    uint32_t group;      // one trace and its impacts
    bool postponed;      // host removed the press that started this sample
};

struct nnb_zpledger_t
{
    nnb_zpshown_t shown[NNB_ZP_SHOWN];
    int next, lastShot;
    uint32_t pass, run, group;
    int32_t from, trigger;

    void clear()
    {
        for (auto &s : shown)
            s.tick = -1;
        next = from = 0;
        pass = run = 1;
        group = 0;
        lastShot = -1;
        trigger = -1;
    }

    static bool shot(int32_t key) { return (key >> 24) == (NNB_ZP_SHOT >> 24); }
    static bool impact(int32_t key) { return key == NNB_ZP_PUFF || key == NNB_ZP_BLOOD; }

    void note(int32_t tick, int32_t key, int32_t press = -1, bool confirmed = false)
    {
        uint32_t id = 0;
        if (shot(key))
        {
            if (++group == 0)
                ++group;
            id = group;
            lastShot = next;
        }
        else if (impact(key) && lastShot >= 0)
        {
            auto const &parent = shown[lastShot];
            if (parent.tick == tick && parent.pass == pass && shot(parent.key))
                id = parent.group;
        }
        shown[next] = { tick, key, confirmed ? tick : -1, confirmed ? UINT32_MAX : pass,
                        confirmed ? run : 0, tick, press, id, false };
        next = (next + 1) & (NNB_ZP_SHOWN - 1);
    }

    static bool better(nnb_zpshown_t const &s, nnb_zpshown_t const *best, int32_t tick, int32_t press)
    {
        if (!best)
            return true;
        if (press >= 0 && (s.press == press) != (best->press == press))
            return s.press == press;
        return best->tick != tick && (s.tick == tick || s.tick < best->tick);
    }

    static bool withinRange(nnb_zpshown_t const &s, int32_t tick, int32_t press, int range)
    {
        if (s.press >= 0 && press >= 0)
            return s.press == press;
        return abs(s.tick - tick) <= range;
    }

    // A replay of a shot doesn't run its trace again. Move the pending
    // impact with it, leaving the original animation and timestamp alone.
    void retime(nnb_zpshown_t &s, int32_t tick)
    {
        s.postponed = false;
        if (s.tick == tick)
            return;
        if (s.group && shot(s.key))
            for (auto &hit : shown)
                if (hit.tick >= 0 && hit.group == s.group && hit.match < 0 && impact(hit.key))
                    hit.tick = tick;
        s.tick = tick;
    }

    // Both the player predictor and the world preview can hear the same
    // sound. The player predictor normally requires an exact tick so a
    // held gun's next round is not mistaken for the first one. If the
    // host removed this particular press, its first sample moves with it.
    void postpone(int32_t press)
    {
        for (auto &s : shown)
            if (s.tick >= 0 && s.match < 0 && s.press == press && (s.key >> 24) == (NNB_ZP_SOUND >> 24))
                s.postponed = true;
    }

    bool shownAt(int32_t tick, int32_t key, int32_t press)
    {
        for (auto &s : shown)
        {
            if (s.tick < 0 || s.key != key || s.match >= 0)
                continue;
            if (s.tick == tick)
                return true;
            if (s.postponed && press >= 0 && s.press == press)
            {
                retime(s, tick);
                s.pass = pass;
                return true;
            }
        }
        return false;
    }

    bool replay(int32_t tick, int32_t key, int32_t press = -1)
    {
        nnb_zpshown_t *best = nullptr;
        for (auto &s : shown)
        {
            if (s.tick < 0 || s.key != key || s.pass == pass)
                continue;
            if (s.match >= 0)
            {
                // A snapshot can rewind the match across this effect.
                if (s.match >= from && abs(s.match - tick) <= NNB_ZP_LATE && better(s, best, tick, press))
                    best = &s;
                continue;
            }
            // The input can arrive several ticks after its stand-in.
            // Keep the full match window for an unconfirmed shot. Other
            // effects retain the shorter window once the tick has passed.
            int const range = s.tick < from && !shot(key) ? NNB_ZP_LATE : NNB_ZP_NEAR;
            if (withinRange(s, tick, press, range) && better(s, best, tick, press))
                best = &s;
        }
        if (!best)
            return false;
        best->pass = pass;
        if (best->match < 0)
            retime(*best, tick);
        return true;
    }

    bool match(int32_t tick, int32_t key, int32_t &first, int32_t press = -1)
    {
        first = -1;
        nnb_zpshown_t *best = nullptr;
        for (auto &s : shown)
        {
            if (s.tick < 0 || s.key != key || s.run == run)
                continue;
            if (s.match == tick)
            {
                s.run = run;
                return true; // already matched on the first execution
            }
            if (s.match < 0 && withinRange(s, tick, press, NNB_ZP_NEAR) && better(s, best, tick, press))
                best = &s;
        }
        if (!best)
            return false;
        first = best->first;
        if (shot(key))
            retime(*best, tick);
        best->match = tick;
        best->run = run;
        return true;
    }

    // A short jump can skip the very tick which links the confirmed
    // sprite to the local preview. Run the inputs we already have until
    // this shot resolves. A badly lagging client still has to catch up.
    bool pendingImpact(int32_t current, int32_t destination) const
    {
        if (destination - current > 3 * NNB_ZP_NEAR)
            return false;
        // A slow client can already have the host's trigger but not
        // have predicted its first shot yet. Preserve the firing row
        // and the following weapon step through a short state jump.
        if (trigger >= 0 && trigger >= current - 1 && trigger < destination)
            return true;
        for (auto const &s : shown)
            if (s.tick >= 0 && s.match < 0 && impact(s.key) &&
                s.tick >= current - NNB_ZP_NEAR && s.tick < destination + NNB_ZP_NEAR)
                return true;
        return false;
    }

    // A long recovery cannot wait for individual shot callbacks. Once
    // the new state has actually loaded, retire only previews of skipped
    // shots. A newer shot and an already matched one are unaffected.
    void jumped(int32_t current, int32_t destination)
    {
        for (auto &s : shown)
            if (s.group && s.match < 0 && s.tick >= 0 &&
                s.tick >= current - NNB_ZP_NEAR && s.tick < destination)
                s.tick = -1;
    }

    uint32_t currentShot() const
    {
        if (lastShot < 0)
            return 0;
        auto const &s = shown[lastShot];
        return shot(s.key) && s.pass == pass && s.tick >= 0 ? s.group : 0;
    }

    bool skipped(int slot, uint32_t id) const
    {
        return id && (unsigned)slot < NNB_ZP_SHOWN && shown[slot].group == id && shown[slot].tick < 0;
    }
};
