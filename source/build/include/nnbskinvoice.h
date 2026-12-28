#pragma once

// These are player events, not global sound replacements. The game still
// owns the channel, sound number, pitch, priority and lifetime of the voice.
enum class NNB_SkinCue { Other, Pain, Death, Grunt, Jump, Land, Fall, Gasp, Yell, OneLiner };

struct nnb_skinvoice_t
{
    char *data = nullptr; // Stable until mixer shutdown. Null keeps the original sample.
    int size = 0;
    int rate = 0;
    bool muted = false;

    nnb_skinvoice_t orDefault(char *sample, int length) const
    {
        return data || muted ? *this : nnb_skinvoice_t{sample, length};
    }
};

// Use the same pack and source slot as the drawn player. Only Shadow
// Warrior supplies a VOC name for exact matches in older ART packs.
nnb_skinvoice_t NNB_SkinVoice(int pack, int slot, NNB_SkinCue cue, char const *original = nullptr);
nnb_skinvoice_t NNB_PlayerVoice(int slot, int local, bool host, NNB_SkinCue cue);
