// Client-side presentation for the first shot of a trigger press. Match the
// real shot against the input tick and hand its artwork over once the game
// reaches the pose already shown by the preview.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

struct nnb_fireevent_t
{
    int32_t shot = -1;
    int32_t firstOpen = -1;
    int weapon = -1;
    int effect = -1;
    int sound = -1;
    uint32_t started = 0;
    int32_t accepted = -1;
    int32_t confirmed = -1;
    int32_t predictedSoundAt = -1;
    bool postponed = false;  // the server replaced this press with a stand-in
};

struct nnb_firefeedback_t : nnb_fireevent_t
{
    int32_t input = -1;
    unsigned buttons = 0;
    int previewLimit = 0;
    int viewFrame = -1;
    bool viewFinished = false;
    bool drawn = false;

    // The host can acknowledge a press before the local simulation
    // gets to its firing tick. Keep those callbacks separate from the
    // next press. Only the newest press controls the weapon artwork.
    nnb_fireevent_t previous[4];
    unsigned next = 0;

    nnb_fireevent_t &at(int32_t tick)
    {
        if (tick >= firstOpen || shot < 0)
            return *this;
        nnb_fireevent_t *found = nullptr;
        for (auto &entry : previous)
            if (entry.shot >= 0 && entry.firstOpen <= tick && (!found || entry.shot > found->shot))
                found = &entry;
        return found ? *found : *this;
    }
};

enum
{
    NNB_FIRE_MATCH_TICKS = 24,
    NNB_FIRE_MATCH_MS = 850,
    NNB_FIRE_VIEW_BLOCKED = -2,
    NNB_FIRE_VIEW_READY = -1,
};

inline nnb_firefeedback_t &NNB_FireFeedback()
{
    static nnb_firefeedback_t feedback;
    return feedback;
}

static inline void NNB_FireLog(nnb_fireevent_t const &f, char const *event, int32_t tick, uint32_t now)
{
    static char const *const enabled = getenv("NNB_FIRELOG");
    if (enabled && *enabled == '1')
        fprintf(stderr, "Weapon feedback %s: input %d tick %d weapon %d sound %d time %u ms\n",
                event, (int)f.shot, (int)tick, f.weapon, f.sound, (unsigned)now);
}

static inline unsigned NNB_FirePressed(nnb_firefeedback_t &f, int32_t tick, unsigned buttons, int weapon)
{
    if (tick < f.input)
        f = {};
    if (f.weapon != weapon)
        f.shot = -1;
    if (tick == f.input)
        return 0;
    unsigned const pressed = buttons & ~f.buttons;
    f.input = tick;
    f.buttons = buttons;
    return weapon >= 0 ? pressed : 0;
}

static inline bool NNB_FirePreview(nnb_firefeedback_t &f, int weapon, int effect, uint32_t now,
                                  int previewLimit = 0, int32_t hostEnd = -1)
{
    if (f.shot >= 0)
    {
        if (f.confirmed < 0 && f.accepted < 0 && now - f.started < NNB_FIRE_MATCH_MS)
            return false;
        f.previous[f.next++ % 4] = f;
    }
    f.shot = f.input;
    // The host may already have published stand-ins for this input and
    // several following ticks. None of those rows can contain this press.
    // Keep its identity, but measure the match window from the first
    // tick still open when the player clicked.
    f.firstOpen = hostEnd > f.input ? hostEnd : f.input;
    f.weapon = weapon;
    f.effect = effect;
    f.previewLimit = previewLimit;
    f.sound = -1;
    f.started = now;
    f.accepted = -1;
    f.confirmed = -1;
    f.predictedSoundAt = -1;
    f.postponed = false;
    f.viewFrame = -1;
    f.viewFinished = false;
    f.drawn = false;
    NNB_FireLog(f, "preview", f.input, now);
    return true;
}

static inline void NNB_FireSoundPlayed(nnb_firefeedback_t &f, int sound)
{
    f.sound = sound;
    NNB_FireLog(f, "sound", f.input, f.started);
}

static inline void NNB_FireDrawn(nnb_firefeedback_t &f, uint32_t now)
{
    if (!f.drawn)
    {
        f.drawn = true;
        NNB_FireLog(f, "drawn", f.input, now);
    }
}

// A host can put a late click on a later tick altogether. The first
// returned trigger row anchors its actual weapon delay. This never
// restarts the local animation, nor does holding fire renew the window.
static inline bool NNB_FireAccepted(nnb_firefeedback_t &f, int32_t tick)
{
    if (f.shot < 0 || f.confirmed >= 0 || f.accepted >= 0 || tick < f.firstOpen ||
        tick - f.firstOpen > NNB_FIRE_MATCH_TICKS)
        return false;
    f.accepted = tick;
    return true;
}

static inline bool NNB_FireInWindow(nnb_fireevent_t const &f, int weapon, int32_t tick)
{
    return f.shot >= 0 && f.weapon == weapon && tick >= f.firstOpen &&
           tick - (f.accepted >= 0 ? f.accepted : f.firstOpen) <= NNB_FIRE_MATCH_TICKS;
}

static inline bool NNB_FireMatches(nnb_fireevent_t const &f, int weapon, int32_t tick, uint32_t now)
{
    return NNB_FireInWindow(f, weapon, tick) &&
           (now - f.started < NNB_FIRE_MATCH_MS || (f.accepted >= 0 && tick >= f.accepted));
}

// A late trigger can be assigned a different simulation tick. Its first
// shot and its sound keep the original input as their common identity.
// A slow picture can outlast the weapon animation's wall-clock timeout
// while the same input is still being replayed. Keep the simulation
// identity without restarting the preview or extending its lifetime.
static inline int32_t NNB_FireOrigin(nnb_fireevent_t const &f, int weapon, int32_t tick)
{
    return (f.confirmed < 0 || f.confirmed == tick) && NNB_FireInWindow(f, weapon, tick) ? f.shot : -1;
}

static inline int32_t NNB_FireSoundOrigin(nnb_fireevent_t const &f, int sample, int32_t tick)
{
    return sample >= 0 && sample == f.sound ? NNB_FireOrigin(f, f.weapon, tick) : -1;
}

static inline void NNB_FireConfirm(nnb_fireevent_t &f, int weapon, int effect, int32_t tick, uint32_t now)
{
    if (f.confirmed < 0 && f.effect == effect && NNB_FireMatches(f, weapon, tick, now))
    {
        f.confirmed = tick;
        NNB_FireLog(f, "confirmed", tick, now);
    }
}

static inline bool NNB_FireConfirmSound(nnb_fireevent_t &f, int weapon, int sound, int32_t tick, uint32_t now,
                                        bool predicted = false)
{
    if (f.sound < 0 || f.sound != sound || (f.confirmed >= 0 && f.confirmed != tick) ||
        !NNB_FireMatches(f, weapon, tick, now))
        return false;
    if (predicted)
    {
        if (f.predictedSoundAt < 0)
            f.predictedSoundAt = tick;
        return f.predictedSoundAt == tick;
    }
    NNB_FireLog(f, "sound matched", tick, now);
    f.sound = -1;
    if (f.confirmed < 0)
        f.confirmed = tick;
    return true;
}

static inline int NNB_FireAge(nnb_firefeedback_t const &f, int weapon, uint32_t now)
{
    uint32_t const age = now - f.started;
    return f.shot >= 0 && f.weapon == weapon && age < NNB_FIRE_MATCH_MS ? (int)age : -1;
}

// A frame of the matching attack, or READY while the weapon is still idle.
// Return the preview frame to draw, or -1 to draw the game's animation.
// Once the game catches up, this press can never re-enter the preview.
static inline int NNB_FireViewFrame(nnb_firefeedback_t &f, int weapon, int32_t tick, uint32_t now,
                                  int gameFrame, int previewFrame)
{
    if (f.shot < 0 || f.viewFinished)
        return -1;

    if (NNB_FireAge(f, weapon, now) < 0 || gameFrame == NNB_FIRE_VIEW_BLOCKED
        || int64_t(tick) - f.shot > NNB_FIRE_MATCH_TICKS
        || (gameFrame == NNB_FIRE_VIEW_READY && f.confirmed >= 0 && tick > f.confirmed))
    {
        f.viewFinished = true;
        return -1;
    }

    // Keep progressing on the local clock while the matching game action is
    // visible but behind. Consider the current local pose before handing off.
    if (previewFrame > f.viewFrame)
        f.viewFrame = previewFrame;
    if (gameFrame >= 0 && tick >= f.shot && gameFrame >= f.viewFrame)
    {
        f.viewFinished = true;
        NNB_FireLog(f, "handoff", tick, now);
        return -1;
    }

    if (f.viewFrame >= 0)
        NNB_FireDrawn(f, now);
    return f.viewFrame;
}
