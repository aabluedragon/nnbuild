// --zeroping's fields: what of this player's own doing is shown at once,
// before the host has played it (every game).
//
//   hitscan       the gun, its sound, and where a bullet lands (glue/nnbzeroping.h)
//   projectiles   a rocket, a grenade, a fireball leaves the gun at once; the
//                 match moves it forward by the shooter's lag (glue/nnbahead.h)
//   environment   what one does to the world: a door, a switch, a lift, an item
//                 picked up, a turret turned, an enemy hit or killed
//                 (glue/nnbahead.h)
//
// All fields are on by default. "on", "true", "yes" and "full" mean "all".
// Use "off", "false", "no" or "none" to disable prediction, or select
// fields by name, joined with "," or "+". Any letter case.
//
// Hitscan is this computer's own (it changes nothing in the match).
// Projectiles change the match (a new one is moved forward by its shooter's
// lag on every machine), so the host's choice decides for everybody in it.
// Environment is drawn only (the match run ahead on this computer): the host's
// turns it on for everybody in its match, a player's own for itself. A
// player's own "off" still turns off all it is shown.
//
// Header-only; needs compat.h.
#pragma once
#ifndef nnbzpfields_h_
#define nnbzpfields_h_

enum
{
    NNB_ZPF_HITSCAN     = 1,
    NNB_ZPF_PROJECTILES = 2,
    NNB_ZPF_ENVIRONMENT = 4,
    NNB_ZPF_ALL         = NNB_ZPF_HITSCAN | NNB_ZPF_PROJECTILES | NNB_ZPF_ENVIRONMENT,
    NNB_ZPF_MATCH       = NNB_ZPF_PROJECTILES | NNB_ZPF_ENVIRONMENT,   // the fields the host decides
};

// The fields <word> names (the set of NNB_ZPF_*), or -1 when it names none of them.
static inline int NNB_ZpFieldsParse(const char *word)
{
    if (!word || !*word)
        return -1;
    static const struct
    {
        const char *name;
        int         fields;
    } words[] = {
        { "on", NNB_ZPF_ALL },              { "true", NNB_ZPF_ALL },           { "yes", NNB_ZPF_ALL },
        { "off", 0 },                       { "false", 0 },                    { "no", 0 },
        { "none", 0 },                      { "all", NNB_ZPF_ALL },            { "full", NNB_ZPF_ALL },
        { "hitscan", NNB_ZPF_HITSCAN },     { "projectiles", NNB_ZPF_PROJECTILES }, { "projectile", NNB_ZPF_PROJECTILES },
        { "environment", NNB_ZPF_ENVIRONMENT }, { "env", NNB_ZPF_ENVIRONMENT },
    };
    int fields = 0;
    for (const char *p = word; *p;)
    {
        size_t n = 0;
        while (p[n] && p[n] != ',' && p[n] != '+')
            n++;
        int found = -1;
        for (auto const &w : words)
            if (strlen(w.name) == n && !Bstrncasecmp(p, w.name, n))
                found = w.fields;
        if (found < 0)
            return -1;
        fields |= found;
        p += n;
        if (*p)
            p++;
    }
    return fields;
}

// The host's projectiles and environment reach every computer in the inputs
// of the match: two bits of every input (bit 0 projectiles, bit 1
// environment), stamped by the host where it bounds the view's age
// (glue/nnbrewind.h; none in lockstep, whose inputs are not the host's to
// change). An input decides for the shot it fires; the newest ones played say
// what this computer shows (g_nnbZpMatch).
extern int g_nnbZeroPing;   // mmulti.cpp: --zeroping (NNB_ZPF_*)
extern int g_nnbZpMatch;    // mmulti.cpp: the match's fields (NNB_ZPF_MATCH), from the inputs played

// The host: the two bits for every input.
static inline uint32_t NNB_ZpMatchStamp(void) { return (uint32_t)(g_nnbZeroPing & NNB_ZPF_MATCH) >> 1; }

// The fields of an input's two bits.
static inline int NNB_ZpMatchOf(uint32_t twoBits) { return (int)(twoBits & 3) << 1; }

// Every computer, when the match plays a tick: what its inputs say.
static inline void NNB_ZpMatchPlayed(uint32_t twoBits) { g_nnbZpMatch = NNB_ZpMatchOf(twoBits); }

// What this computer shows at once: its own hitscan; the match's projectiles;
// environment when the match or this player asks for it. Its own "off" turns
// all of it off.
static inline int NNB_ZpShown(void)
{
    if (!(g_nnbZeroPing & NNB_ZPF_ALL))
        return 0;
    return (g_nnbZeroPing & NNB_ZPF_HITSCAN) | (g_nnbZpMatch & NNB_ZPF_PROJECTILES)
           | ((g_nnbZpMatch | g_nnbZeroPing) & NNB_ZPF_ENVIRONMENT);
}

// For the log: "hitscan, projectiles" ("off" for none).
static inline const char *NNB_ZpFieldsName(int fields)
{
    static char buf[48];
    if (!(fields & NNB_ZPF_ALL))
        return "off";
    buf[0] = 0;
    if (fields & NNB_ZPF_HITSCAN)
        strcat(buf, "hitscan");
    if (fields & NNB_ZPF_PROJECTILES)
        strcat(buf, buf[0] ? ", projectiles" : "projectiles");
    if (fields & NNB_ZPF_ENVIRONMENT)
        strcat(buf, buf[0] ? ", environment" : "environment");
    return buf;
}

#endif
