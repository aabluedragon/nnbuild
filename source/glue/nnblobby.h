// Text a game puts in the lobby's list of matches, shared by the games.
#pragma once
#ifndef nnblobby_h_
#define nnblobby_h_

#include <ctype.h>
#include <stddef.h>
#include <stdio.h>
#include "nnbdefaults.h"   // NNB_SOURCE_PORT, NNB_VERSION

// A dedicated host occupies one transport slot, even in an empty match.
// Apply this only to counts that include that slot, never to the roster.
static inline int NNB_PlayableSlots(int slots, int hostSpectates)
{
    return slots > 0 ? slots - (hostSpectates != 0) : 0;
}

#ifdef __cplusplus
// Late-join matches allocate the maximum roster up front. Count the
// occupied places when showing the current game in the lobby or save menu.
template <typename Slot, size_t N>
static inline int NNB_PlayersPresent(int head, Slot const (&next)[N], bool hostSpectates)
{
    int count = 0;
    for (int i = head; (size_t)i < N && (size_t)count < N; i = next[i])
        ++count;
    return NNB_PlayableSlots(count, hostSpectates);
}
#endif

// The games' own names are written for their menu fonts, all in capitals:
// "RED LIGHT DISTRICT" becomes "Red Light District" for the list.
static inline const char *NNB_LobbyTitleCase(const char *name, char *out, size_t size)
{
    int wordStart = 1;
    size_t i = 0;
    for (; name && name[i] && i + 1 < size; i++)
    {
        char const c = name[i];
        out[i] = wordStart ? c : (char)tolower((unsigned char)c);
        wordStart = !isalnum((unsigned char)c) && c != '\'';
    }
    if (size)
        out[i] = 0;
    return out;
}

// Sets one "key=value" of what the match says about itself (masterserver.h
// lists the keys): Duke passes Masterserver_SetInfo, the other games
// NNB_SetInfo (netshared.h), which is that same function when it is linked.
typedef void (*nnb_setinfo_t)(const char *key, const char *value);

// What every game says the same way: which program hosts the match, and which
// kind of program it is (a player can join a running match only from the same
// kind, 32-bit or 64-bit).
static inline void NNB_SetHostInfo(nnb_setinfo_t set)
{
    if (!set) return;
    set("port", NNB_SOURCE_PORT);
    set("portver", NNB_VERSION);
    set("bits", sizeof(void *) == 8 ? "64" : "32");
}

// The match, in the words of the lobby's list. Each game fills it from its
// own state; NULL text is said as nothing.
typedef struct
{
    const char *edition;    // the game data ("Duke Nukem 3D Shareware" ...)
    int         userMap;    // 1: a map file, 0: one of the game's own levels
    const char *mapTitle;   // that level's title
    const char *mode;       // the kind of match
    int         monsters;   // 1: with monsters
    int         skill;      // their skill, counted from 1 (0: not said)
    const char *skillName;
    int         web;        // 1: players in web browsers are taken
    int         titleCase;  // 1: the names are written in capitals for a menu
                            //    font: "HARD ASS" becomes "Hard Ass"
} nnb_matchinfo_t;

static inline void NNB_SetMatchInfo(nnb_setinfo_t set, const nnb_matchinfo_t *m)
{
    if (!set) return;
    char text[64], skill[12] = "";
    set("edition", m->edition ? m->edition : "");
    set("maptype", m->userMap ? "user" : "level");
    set("maptitle", !m->mapTitle ? "" : m->titleCase ? NNB_LobbyTitleCase(m->mapTitle, text, sizeof(text)) : m->mapTitle);
    set("mode", !m->mode ? "" : m->titleCase ? NNB_LobbyTitleCase(m->mode, text, sizeof(text)) : m->mode);
    set("monsters", m->monsters ? "1" : "0");
    if (m->monsters && m->skill > 0)
        snprintf(skill, sizeof(skill), "%d", m->skill);
    set("skill", skill);
    set("skillname", !(m->monsters && m->skillName) ? "" : m->titleCase ? NNB_LobbyTitleCase(m->skillName, text, sizeof(text)) : m->skillName);
    set("web", m->web ? "1" : "0");
}

#endif
