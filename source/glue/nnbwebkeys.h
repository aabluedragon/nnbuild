// Ctrl off the default keys (NNBuild 1.0.33): in a web browser, Ctrl+W closes
// the tab, and a player who crouched with Ctrl while walking with W lost the
// game. Every game's default keys now leave both Ctrl keys free and crouch on
// C (what C did before moves to Z, or is let go).
//
// Key settings a browser saved before keep their keys, except those still on
// the old defaults: those move once to the new ones (NNB_WebKeysOffCtrl). A
// key the player chose stays where the player put it.
//
// Header-only, no engine headers needed.
#pragma once
#ifndef nnbwebkeys_h_
#define nnbwebkeys_h_

#include <stdint.h>
#include <string.h>

// Saved in the game's setup file once the keys have been moved. 3, not 1:
// Shadow Warrior's web page of 1.0.7 to 1.0.32 saved its own WebKeyVersion
// (1, then 2, the latter with Ctrl kept as a second crouch key), and those
// keys must still be moved.
#define NNB_WEBKEY_VERSION 3

enum { NNB_KEY_NONE = 0xff };

// Function <func>'s key <from> becomes <to> (NNB_KEY_NONE: no key). Only if
// <ifFunc> (when not -1) was on <ifKey> before any key moved, and only to a
// key no other function has. A function that has <to> already just loses <from>.
typedef struct
{
    int     func;
    uint8_t from, to;
    int     ifFunc;
    uint8_t ifKey;
} nnb_keymove_t;

static inline bool NNB_KeyUnbound(uint8_t k) { return k == 0 || k == NNB_KEY_NONE; }

static inline bool NNB_FuncHasKey(const uint8_t (*keys)[2], int func, uint8_t key)
{
    return keys[func][0] == key || keys[func][1] == key;
}

// Moves the keys in <keys> (<numFuncs> functions, two keys each) by <moves>,
// in order. <changed> (numFuncs entries, may be null) is set for each function
// whose keys changed, for the caller to bind them again. True if any did.
static inline bool NNB_WebKeysOffCtrl(uint8_t (*keys)[2], int numFuncs, const nnb_keymove_t *moves, int numMoves,
                                      bool *changed)
{
    uint8_t before[256][2];
    if (numFuncs > 256)
        return false;
    memcpy(before, keys, (size_t)numFuncs * 2);
    if (changed)
        memset(changed, 0, (size_t)numFuncs * sizeof(bool));

    bool any = false;
    for (int m = 0; m < numMoves; m++)
    {
        nnb_keymove_t const &mv = moves[m];
        if (mv.func < 0 || mv.func >= numFuncs)
            continue;
        if (mv.ifFunc >= 0 && (mv.ifFunc >= numFuncs || !NNB_FuncHasKey(before, mv.ifFunc, mv.ifKey)))
            continue;
        for (int s = 0; s < 2; s++)
        {
            if (keys[mv.func][s] != mv.from)
                continue;
            if (mv.to != NNB_KEY_NONE && NNB_FuncHasKey(keys, mv.func, mv.to))
            {
                // It has the new key already (Shadow Warrior's web keys of
                // 1.0.32: crouch on C, and the left Ctrl too): the old one goes.
                keys[mv.func][s] = NNB_KEY_NONE;
                if (changed)
                    changed[mv.func] = true;
                any = true;
                continue;
            }
            if (mv.to != NNB_KEY_NONE)
            {
                bool taken = false;
                for (int f = 0; f < numFuncs; f++)
                    if (NNB_FuncHasKey(keys, f, mv.to))
                        taken = true;
                if (taken)
                    continue;
            }
            keys[mv.func][s] = mv.to;
            if (changed)
                changed[mv.func] = true;
            any = true;
        }
        // The first key is the one menus show: keep a key there if there is one.
        if (NNB_KeyUnbound(keys[mv.func][0]) && !NNB_KeyUnbound(keys[mv.func][1]))
        {
            keys[mv.func][0] = keys[mv.func][1];
            keys[mv.func][1] = NNB_KEY_NONE;
        }
    }
    return any;
}

#endif
