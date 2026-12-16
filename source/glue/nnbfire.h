// Client-side presentation for the first shot of a trigger press. Match the
// real shot against the input tick and hand its artwork over once the game
// reaches the pose already shown by the preview.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

struct nnb_firefeedback_t
{
    int32_t input = -1;
    unsigned buttons = 0;
    int32_t shot = -1;
    int weapon = -1;
    int effect = -1;
    int previewLimit = 0;
    int sound = -1;
    uint32_t started = 0;
    int32_t confirmed = -1;
    int32_t predictedSoundAt = -1;
    int viewFrame = -1;
    bool viewFinished = false;
    bool drawn = false;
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

static inline void NNB_FireLog(nnb_firefeedback_t const &f, char const *event, int32_t tick, uint32_t now)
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

static inline bool NNB_FirePreview(nnb_firefeedback_t &f, int weapon, int effect, uint32_t now, int previewLimit = 0)
{
    // Keep an outstanding shot until its effects can be matched, even if a
    // second press races the first shot through the input queue.
    if (f.shot >= 0 && f.confirmed < 0 && now - f.started < NNB_FIRE_MATCH_MS)
        return false;
    f.shot = f.input;
    f.weapon = weapon;
    f.effect = effect;
    f.previewLimit = previewLimit;
    f.sound = -1;
    f.started = now;
    f.confirmed = -1;
    f.predictedSoundAt = -1;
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

static inline bool NNB_FireMatches(nnb_firefeedback_t const &f, int weapon, int32_t tick, uint32_t now)
{
    return f.shot >= 0 && f.weapon == weapon && tick >= f.shot && tick - f.shot <= NNB_FIRE_MATCH_TICKS
           && now - f.started < NNB_FIRE_MATCH_MS;
}

static inline void NNB_FireConfirm(nnb_firefeedback_t &f, int weapon, int effect, int32_t tick, uint32_t now)
{
    if (f.confirmed < 0 && f.effect == effect && NNB_FireMatches(f, weapon, tick, now))
    {
        f.confirmed = tick;
        NNB_FireLog(f, "confirmed", tick, now);
    }
}

static inline bool NNB_FireConfirmSound(nnb_firefeedback_t &f, int weapon, int sound, int32_t tick, uint32_t now,
                                        bool predicted = false)
{
    if (f.sound < 0 || f.sound != sound || !NNB_FireMatches(f, weapon, tick, now))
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

    if (gameFrame >= 0 && tick >= f.shot && gameFrame >= f.viewFrame)
    {
        f.viewFinished = true;
        NNB_FireLog(f, "handoff", tick, now);
        return -1;
    }

    // Keep the last preview pose while the game plays its earlier frames.
    // An input backlog or a snapshot can delay the handoff.
    if (gameFrame == NNB_FIRE_VIEW_READY && previewFrame > f.viewFrame)
        f.viewFrame = previewFrame;
    if (f.viewFrame >= 0)
        NNB_FireDrawn(f, now);
    return f.viewFrame;
}
