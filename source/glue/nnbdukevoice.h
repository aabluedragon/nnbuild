#pragma once

#include "nnbskin.h"
#include "nnbskinvoice.h"

constexpr int NNB_DUKE_DEAD = 41;

// Both Duke-family sound engines pass the post-script sound here, before
// any built-in monster voice remap. A talk flag alone isn't enough. Some
// breathing and damage samples also have it and Shelly's lines often don't.
static inline NNB_SkinCue NNB_DukeVoiceCue(int num, int flags, char const *file, bool fury)
{
    using Cue = NNB_SkinCue;
    if (flags & SF_LOOP) return Cue::Other;
    if (fury)
    {
        // Aftershock separates player quips from other DLC dialogue.
        if (file && !Bstrncasecmp(file, "sounds_dlc/shelly/oneliners/", 28)) return Cue::OneLiner;
        if (!file || Bstrncasecmp(file, "sounds/shelly/", 14)) return Cue::Other;
        file += 14;
        if (!Bstrncasecmp(file, "death/", 6) || !Bstrncasecmp(file, "pain/hurtfatal", 14)) return Cue::Death;
        if (!Bstrncasecmp(file, "pain/", 5)) return Cue::Pain;
        if (!Bstrncasecmp(file, "breath/", 7)) return Cue::Gasp;
        if (!Bstrncasecmp(file, "grunt/", 6)) return Cue::Grunt;
        if (!Bstrncasecmp(file, "voiceover/", 10) || !Bstrncasecmp(file, "shelly_uwatertalk.", 18)) return Cue::OneLiner;
        return Cue::Other;
    }
    if (num == DUKE_LAND) return Cue::Land;
    if (num == DUKE_SCREAM) return Cue::Fall;
    // WWII GI reuses difficulty lines as two unflagged kill quips.
    // Its DUKE_KILLED4 slot (270) contains the soldier's death cry.
    if (file && ((num == JIBBED_ACTOR5 && !Bstrcasecmp(file, "diff4.voc")) ||
                 (num == JIBBED_ACTOR6 && !Bstrcasecmp(file, "diff1.voc")))) return Cue::OneLiner;
    if (num == 270 && file && !Bstrcasecmp(file, "gdideth2.voc")) return Cue::Death;
    if (!(flags & SF_TALK)) return Cue::Other;
    // DUKE_DEAD, BREATHING, EXHALING and LONGTERM_PAIN2..8 are fixed
    // sound numbers in the original CONs. Leonard shares these slots.
    if (num == NNB_DUKE_DEAD) return Cue::Death;
    if (num == DUKE_LONGTERM_PAIN || num == DUKE_LAND_HURT || (num >= 274 && num <= 276) ||
        (num >= 304 && num <= 307)) return Cue::Pain;
    if (num == DUKE_GRUNT || num == DUKE_SEARCH || (num == DUKE_SEARCH2 && file && !Bstrncasecmp(file, "ln_pain", 7)))
        return Cue::Grunt;
    if (num == 23 || num == 24 || num == DUKE_GASP || num == DUKE_USEMEDKIT) return Cue::Gasp;
    if (num == DUKE_DRINKING || num == DUKE_TAKEPILLS || num == DUKE_CRACK_FIRST) return Cue::Other;
    // Map triggers can attach a Duke line to the player using an ambience
    // slot (notably 189 at the start of E1L1). Ambient emitters never get
    // here. Leave the prison announcement and alien dialogue alone.
    if (num == 181 || num == 241 || num == 242) return Cue::Other;
    return Cue::OneLiner;
}

static inline nnb_skinvoice_t NNB_DukeVoice(int num, int flags, char const *file, bool fury, int source,
                                            unsigned slots = MAXPLAYERS)
{
    int slot = screenpeek;
    if (source >= 0)
    {
        if ((unsigned)source >= MAXSPRITES || sprite[source].picnum != APLAYER) return {};
        slot = sprite[source].yvel;
    }
    if ((unsigned)slot >= slots || !g_player[slot].ps ||
        (source >= 0 && g_player[slot].ps->i != source)) return {};
    return NNB_PlayerVoice(slot, myconnectindex, myconnectindex == connecthead, NNB_DukeVoiceCue(num, flags, file, fury));
}
