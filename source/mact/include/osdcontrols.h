#pragma once

#include "osd.h"
#include "vfs.h"
#include "nnbimport.h"

// Some games build their controls menu from gamefunc_* binds. Games that
// map keys independently can leave this empty and use console commands too.
struct ControlBindMenu
{
    uint8_t (*keys)[2];
    int count;
    int32_t (*action)(char const *);
    int console;
    int (*mouseAlias)(char const *);
    int (*actionAlias)(char const *);
    int (*extraBind)(osdcmdptr_t);
};

void CONTROL_RegisterBindCommands(ControlBindMenu menu = {});
void CONTROL_WriteBinds(buildvfs_FILE fp);

// Game-owned backing storage for the common CFG importer. Keep the menu,
// runtime mappings and next saved settings in sync.
struct ControlProfile
{
    uint8_t (*keys)[2];
    int count, console;
    int32_t (*action)(char const *);
    int32_t (*analog)(char const *);
    void (*mapKey)(int, uint8_t, uint8_t, uint8_t, uint8_t);
    void (*storeButton)(bool, int, int, int);
    int32_t (*digital)[2];
    int32_t *axes, *scale, *invert, *dead, *saturate;
    void (*setZone)(int) = nullptr;
    bool (*preference)(char const *, char const *) = NNB_ApplyPlayerSetting;
    int32_t *mouseScale = nullptr;
};
int CONTROL_ApplyProfile(nnb_profile_t const &settings, ControlProfile const &profile);
