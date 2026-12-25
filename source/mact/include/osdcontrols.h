#pragma once

#include "osd.h"
#include "vfs.h"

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
