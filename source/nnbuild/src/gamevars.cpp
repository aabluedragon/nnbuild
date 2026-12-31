//-------------------------------------------------------------------------
/*
Copyright (C) 1996, 2003 - 3D Realms Entertainment
Copyright (C) 2000, 2003 - Matt Saettler (EDuke Enhancements)
Copyright (C) 2004, 2007 - EDuke32 developers

This file is part of EDuke32

EDuke32 is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License version 2
as published by the Free Software Foundation.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
*/
//-------------------------------------------------------------------------

#include <set>
#include "duke3d.h"
#include "gamedef.h"
#include "osd.h"
#include "gamevars.h"
#include "gamestructures.h"
#include "net_predict.h"

int Gv_SimValue(gamevar_t const &var, int value); // NNBuild: see below
bool VM_InGameLogic(void);
gamevar_t aGameVars[MAXGAMEVARS];
gamearray_t aGameArrays[MAXGAMEARRAYS];
int g_gameVarCount = 0;
int g_gameArrayCount = 0;
bool g_gvDrawWrites;
uint8_t g_gameArrayDrawn[MAXGAMEARRAYS];

void Gv_RefreshPointers(void);
extern void G_FreeMapState(int mapnum);

static void Gv_FreeMapStates(void)
{
    for (int i=0; i<(MAXVOLUMES*MAXLEVELS); i++)
        if (g_mapInfo[i].savedstate)
            G_FreeMapState(i);
}

static int Gv_ReadMapStatePayload(int fil, mapstate_t *save, intptr_t *discardValues)
{
    if (kdfread(save, sizeof(mapstate_t), 1, fil) != 1)
        return 1;

    bool const discard = discardValues != nullptr;

    if (!discard)
        Bmemset(&save->vars[0], 0, sizeof(save->vars));

    for (int j=0; j<g_gameVarCount; j++)
    {
        if (aGameVars[j].flags & GAMEVAR_NORESET)
            continue;

        int count = 0;

        if (aGameVars[j].flags & GAMEVAR_PERPLAYER)
            count = MAXPLAYERS;
        else if (aGameVars[j].flags & GAMEVAR_PERACTOR)
            count = MAXSPRITES;

        if (count <= 0)
            continue;

        intptr_t *dest = discardValues;

        if (!discard)
        {
            save->vars[j] = (intptr_t*)Xcalloc(count, sizeof(intptr_t));
            dest = save->vars[j];
        }

        if (kdfread(dest, sizeof(intptr_t), count, fil) != count)
            return 1;
    }

    return 0;
}

static void Gv_Free(void) /* called from Gv_ReadSave() and Gv_ResetVars() */
{
    for (auto& gameVar : aGameVars)
    {
        if (gameVar.flags & GAMEVAR_USER_MASK)
            ALIGNED_FREE_AND_NULL(gameVar.pValues);
        gameVar.flags |= GAMEVAR_RESET;
    }

    for (auto& gameArray : aGameArrays)
    {
        if (gameArray.flags & GAMEARRAY_ALLOCATED)
            ALIGNED_FREE_AND_NULL(gameArray.pValues);
        gameArray.flags |= GAMEARRAY_RESET;
    }

    g_gameVarCount=g_gameArrayCount=0;

    hash_init(&h_gamevars);
    hash_init(&h_arrays);

    return;
}

void Gv_Clear(void)
{
    Gv_Free();

    // Now, only do work that Gv_Free() hasn't done.
    for (auto& gameVar : aGameVars)
        DO_FREE_AND_NULL(gameVar.szLabel);

    for (auto& gameArray : aGameArrays)
        DO_FREE_AND_NULL(gameArray.szLabel);

    for (auto i : vmStructHashTablePtrs)
        hash_free(i);

    return;
}

// NNBuild: the system variables and arrays that point into the program
// (DMFLAGS, gotpic, every structure shortcut...) are saved with the host's
// addresses. A player whose program has other addresses (a web browser: the
// first script that read one crashed there) must keep its own; they are kept
// by name across the load, so no list has to be kept in step by hand.
struct gv_ownPointer { char const *label; intptr_t value, defaultValue; unsigned int flags; };

static gv_ownPointer *Gv_KeepOwnPointers(int &count, bool arrays)
{
    count = 0;
    auto *kept = (gv_ownPointer *)Xmalloc(sizeof(gv_ownPointer) * (arrays ? MAXGAMEARRAYS : MAXGAMEVARS));
    if (arrays)
    {
        for (int i = 0; i < g_gameArrayCount; i++)
            if ((aGameArrays[i].flags & GAMEARRAY_SYSTEM) && aGameArrays[i].szLabel)
                kept[count++] = { Xstrdup(aGameArrays[i].szLabel), (intptr_t)aGameArrays[i].pValues, 0, (unsigned int)aGameArrays[i].flags };
    }
    else
    {
        for (int i = 0; i < g_gameVarCount; i++)
            if ((aGameVars[i].flags & (GAMEVAR_PTR_MASK | GAMEVAR_SYSTEM)) && aGameVars[i].szLabel)
                kept[count++] = { Xstrdup(aGameVars[i].szLabel), aGameVars[i].lValue, aGameVars[i].defaultValue, aGameVars[i].flags };
    }
    return kept;
}

static gv_ownPointer const *Gv_FindOwnPointer(gv_ownPointer const *kept, int count, char const *label)
{
    for (int i = 0; i < count; i++)
        if (!Bstrcmp(kept[i].label, label))
            return &kept[i];
    return nullptr;
}

static void Gv_RestoreOwnPointers(gv_ownPointer *vars, int numVars, gv_ownPointer *arrays, int numArrays)
{
    for (int i = 0; i < g_gameVarCount; i++)
        if (aGameVars[i].flags & GAMEVAR_PTR_MASK)
        {
            // A variable may be a pointer on one computer and a plain value on
            // another (rendmode: a program without OpenGL keeps 0 there).
            if (auto const *own = Gv_FindOwnPointer(vars, numVars, aGameVars[i].szLabel))
            {
                // GAMEVAR_SYNCCHECK too: whether the game logic reads it as every
                // computer's value is this program's (rendmode: a host from before).
                aGameVars[i].flags = (aGameVars[i].flags & ~(GAMEVAR_PTR_MASK | GAMEVAR_SYNCCHECK)) | (own->flags & (GAMEVAR_PTR_MASK | GAMEVAR_SYNCCHECK));
                aGameVars[i].lValue = own->value;
                aGameVars[i].defaultValue = own->defaultValue;
            }
            else
            {
                LOG_F(WARNING, "Saved game: system variable %s is unknown here", aGameVars[i].szLabel);
                aGameVars[i].flags &= ~GAMEVAR_PTR_MASK;
                aGameVars[i].lValue = aGameVars[i].defaultValue = 0;
            }
        }
    for (int i = 0; i < g_gameArrayCount; i++)
        if (aGameArrays[i].flags & GAMEARRAY_SYSTEM)
        {
            if (auto const *own = Gv_FindOwnPointer(arrays, numArrays, aGameArrays[i].szLabel))
                aGameArrays[i].pValues = (intptr_t *)own->value;
            else
                LOG_F(WARNING, "Saved game: system array %s is unknown here", aGameArrays[i].szLabel);
        }
}

static void Gv_FreeOwnPointers(gv_ownPointer *&kept, int count)
{
    if (!kept)
        return;
    for (int i = 0; i < count; i++)
        Xfree((void *)kept[i].label);
    DO_FREE_AND_NULL(kept);
}

// NNBuild: Ion Fury's variables that hold one player's state, made
// per-player (GAMEVAR_EACHPLAYER, gamevars.h). Found by reading its scripts
// (base game and Aftershock): shared variables the player's own code writes
// (the player actor, the events run for a player, the states those call) and
// nothing else writes, the screen shake and a few the items or the world also
// set for the player (held buttons, the face, damage and sizzling).
static char const *const g_furyEachPlayerVars[] = {
    "bike_rank_stat", "bobcounter2", "bombette_throw", "buffer_menu", "cancel_rejump", "dialog_counter",
    "dialog_display", "dialog_lineslow", "dialog_n1", "dialog_n2", "dialog_numlines", "dialog_portrait",
    "fallcount", "flash_keycards", "fly_z", "get_aaa_temp", "gfy", "gfy_f",
    "gun_pos2", "hitwall", "hlaugh_return", "hub_health_trans", "hud_shade_nextsector", "killplayer",
    "lam_hit", "lam_hitsect", "lam_hitx", "lam_hity", "lam_hitz",
    "load_game", "main_smg_fired", "minigun_heat", "minigun_shell_temp", "nogrunting", "nosavespam",
    "other_smg", "other_smg_toggle", "p_crouch_z", "p_dead_count", "p_dead_count2", "p_drown_dmg",
    "p_face_angry", "p_face_grin", "p_face_idle", "p_footpal", "p_jump_sound", "p_keyflash_delay",
    "p_killfall_buffer", "p_ladder_ang", "p_ladder_horiz", "p_ladder_push", "p_ladder_x", "p_ladder_y",
    "p_ladder_z", "p_ladderid", "p_laddermounted", "p_last_hp", "p_lastxv", "p_lastyv",
    "p_lastz", "p_need_discard_quote", "p_need_land_z", "p_need_water_land", "p_need_water_ls", "p_need_water_rise",
    "p_pl_ang", "p_prompt_temp", "p_roll_fast", "p_save_x", "p_save_y", "p_save_z",
    "p_secret_quote", "p_sizzled_count", "p_skiplastgib", "p_skiplastkill", "p_slimedmg_count", "p_want_angry",
    "p_xvel", "payne_mode", "paynekiller", "photomode_flags", "photomode_usehold", "player_has_cheated",
    "press_alt", "press_backward", "press_crouch", "press_forward", "press_jump", "press_kick",
    "press_left", "press_reload", "press_right", "profiler", "reset_time_input", "shakeitbaby",
    "shakeitbaby_killer", "shakeitbabylow", "shakeitbabymed", "shakeitbabysm", "shakeitbabysm_fu", "shakeitbabysm_fu_c",
    "skip_enter_autosave", "smooth_weaponcount", "started_from_beginning", "testsnd", "w0alt", "w1_sparkle",
    "w2alt", "w2alt_count", "w3alt", "w3alt_ammo", "w3alt_count", "w3alt_lastinv",
    "w4alt_zing", "w5_sparkle", "w5alt", "w5alt_delay", "w5alt_delay2", "w6_sparkle",
    "way_nearest", "way_num", "weapon1_alt", "weapon1_alt_skill", "weapon1_alt_time", "weapon_horiz",
    "weapon_horiz_real", "weapon_look_ang", "weapon_mini_fire", "weapon_pos", "weapon_recoilamt", "weapon_recoilflags",
    "weapon_recoilspeed", "weapon_strafe", "weapon_sway2", "weapon_xoffset2", "weaponcycle", "weaponlast",
    "zoom_target"
};

bool Gv_EachPlayerVar(char const *label)
{
    for (char const *name : g_furyEachPlayerVars)
        if (!Bstrcmp(name, label))
            return true;
    return false;
}

// A saved game made before those variables were per-player holds them shared,
// but the scripts were compiled for per-player ones: each takes the saved value
// for every player (also in the saved states of levels left).
static char const *const g_furyEachPlayerArrays[] = { "num_targets", "pocket_list", "dialog_linecount" };

bool Gv_EachPlayerArray(char const *label)
{
    for (auto name : g_furyEachPlayerArrays)
        if (!Bstrcmp(name, label))
            return true;
    return false;
}

// Which block code running for this player uses: its own; the predicted copy
// while the local player is predicted or drawn from the prediction; the first
// player's for code that runs for no player (writes go to every block).
int Gv_ArrayPlayerBlock(int const playerNum)
{
    if ((unsigned)playerNum >= MAXPLAYERS)
        return connecthead & (MAXPLAYERS - 1);
    if (playerNum == myconnectindex && g_player[playerNum].ps == &predictedPlayer)
        return MAXPLAYERS;
    return playerNum;
}

void Gv_PredictEachPlayerArrays(int const playerNum)
{
    for (int i = 0; i < g_gameArrayCount; i++)
        if ((aGameArrays[i].flags & GAMEARRAY_EACHPLAYER) && (unsigned)playerNum < MAXPLAYERS)
        {
            size_t const block = Gv_GetArrayAllocSizeForCount(i, Gv_ArrayScriptSize(i));
            Bmemcpy((char *)aGameArrays[i].pValues + block * MAXPLAYERS, (char *)aGameArrays[i].pValues + block * playerNum, block);
        }
}

// Fury keeps the contents of the pocket, timed powerups and alternate
// ammo outside DukePlayer_t. Some of these even survive a map restore.
// Use each script's starting values (the special weapon starts at -1)
// without touching settings, score, or another player's state.
void Gv_ResetFuryLoadout(int const playerNum)
{
    static char const *const equipment[] = {
        "p_armor_type", "p_hazard_amount", "p_pizza_health", "p_pizza_count", "p_item_pocket", "p_item_pocket_text",
        "p_have_dart", "p_dart_pal", "p_firstgrenade", "p_firstcluster", "p_firstgas", "p_disperser_last",
        "p_curr_subweapon_2", "p_curr_subweapon_7", "p_cluster_ammo_amount", "p_gas_ammo_amount",
        "p_shotgun_ammo_amount", "p_grenade_ammo_amount", "bombette_ammo", "bombette_throw", "pup_bomb_safety",
        "other_smg", "other_smg_toggle", "main_smg_fired", "minigun_heat", "p_quickbaton", "p_quickbaton_last",
        "p_pup_bomb_time", "p_pup_bomb_before", "p_pup_bomb_ammo", "p_pup_bomb_got", "p_pup_old_kickback",
        "p_pup_weapspecial_type", "p_pup_weapspecial_before", "p_pup_weapspecial_ammo", "p_pup_weapspecial_got",
        "p_pup_weapspecial_oldkick", "p_pup_reset_fire", "p_pup_radar_time", "p_pup_damage_time", "p_pup_jump_time",
        "p_pup_golden_gun_time", "p_pup_surge_time", "p_pup_surge_toggle", "p_pup_defense_time",
        "p_pup_vampire_health_pool", "p_pup_invulnerable_time", "p_pup_boom_bag",
    };
    for (auto name : equipment)
    {
        int const id = hash_find(&h_gamevars, name);
        if (id < 0)
            continue;
        auto const &var = aGameVars[id];
        if ((var.flags & (GAMEVAR_USER_MASK | GAMEVAR_PTR_MASK | GAMEVAR_SYSTEM)) == GAMEVAR_PERPLAYER)
            Gv_SetVar(id, var.defaultValue, -1, playerNum);
    }

    int const pocket = hash_find(&h_arrays, "pocket_list");
    if (pocket >= 0 && (aGameArrays[pocket].flags & GAMEARRAY_EACHPLAYER))
    {
        auto const bytes = Gv_GetArrayAllocSizeForCount(pocket, Gv_ArrayScriptSize(pocket));
        Bmemset((char *)aGameArrays[pocket].pValues + bytes * Gv_ArrayPlayerBlock(playerNum), 0, bytes);
    }
}

// A save from before the arrays were per-player: every player gets the one array.
static void Gv_MakeEachPlayerArrays(void)
{
    if (!FURY)
        return;
    for (int i = 0; i < g_gameArrayCount; i++)
    {
        auto &arr = aGameArrays[i];
        if ((arr.flags & (GAMEARRAY_EACHPLAYER | GAMEARRAY_SYSTEM | GAMEARRAY_VARSIZE | GAMEARRAY_BITMAP)) || !Gv_EachPlayerArray(arr.szLabel)
            || arr.size <= 0)
            continue;
        size_t const block = Gv_GetArrayAllocSize(i);
        auto const values = (intptr_t *)Xaligned_alloc(ARRAY_ALIGNMENT, block * (MAXPLAYERS + 1));
        for (int p = 0; p <= MAXPLAYERS; p++)
            Bmemcpy((char *)values + block * p, arr.pValues, block);
        if (arr.flags & GAMEARRAY_ALLOCATED)
            ALIGNED_FREE_AND_NULL(arr.pValues);
        arr.pValues = values;
        arr.flags |= GAMEARRAY_ALLOCATED | GAMEARRAY_EACHPLAYER;
        arr.size *= MAXPLAYERS + 1;
    }
}

static void Gv_MakeEachPlayerVars(void)
{
    if (!FURY)
        return;
    for (int i = 0; i < g_gameVarCount; i++)
    {
        auto &var = aGameVars[i];
        if ((var.flags & (GAMEVAR_USER_MASK | GAMEVAR_PTR_MASK | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL)) || !Gv_EachPlayerVar(var.szLabel))
            continue;
        intptr_t const value = var.lValue;
        var.flags |= GAMEVAR_PERPLAYER | GAMEVAR_EACHPLAYER;
        var.pValues = (intptr_t *)Xcalloc(MAXPLAYERS, sizeof(intptr_t));
        for (int p = 0; p < MAXPLAYERS; p++)
            var.pValues[p] = value;
        if (var.flags & GAMEVAR_NORESET)
            continue;
        for (auto &mapInfo : g_mapInfo)
            if (mapInfo.savedstate)
            {
                intptr_t const saved = (intptr_t)mapInfo.savedstate->vars[i];
                mapInfo.savedstate->vars[i] = (intptr_t *)Xcalloc(MAXPLAYERS, sizeof(intptr_t));
                for (int p = 0; p < MAXPLAYERS; p++)
                    mapInfo.savedstate->vars[i][p] = saved;
            }
    }
}

// NNBuild: the late-join snapshot is the same for 32-bit and 64-bit programs.
// A saved game writes the variable and array records whole, and they hold
// pointers and intptr_t values (8 bytes in a 64-bit program, 4 in a 32-bit
// one: a web browser's usual build). The snapshot writes them field by field
// with fixed sizes: every intptr_t value as 64 bits, read back into this
// program's intptr_t (a script's values fit in 32 bits). Pointers are not
// written; a program keeps its own (Gv_KeepOwnPointers).
static void Gv_WriteInt64s(intptr_t const *values, int count, FILE *fil)
{
    if (count <= 0)
        return;
    auto *wide = (int64_t *)Xmalloc(sizeof(int64_t) * count);
    for (int i = 0; i < count; i++)
        wide[i] = B_LITTLE64((int64_t)values[i]);
    dfwrite(wide, sizeof(int64_t), count, fil);
    Xfree(wide);
}

static int Gv_ReadInt64s(intptr_t *values, int count, int fil)
{
    if (count <= 0)
        return 0;
    auto *wide = (int64_t *)Xmalloc(sizeof(int64_t) * count);
    int const ok = kdfread(wide, sizeof(int64_t), count, fil) == count;
    if (ok)
        for (int i = 0; i < count; i++)
            values[i] = (intptr_t)(int64_t)B_LITTLE64(wide[i]);
    Xfree(wide);
    return ok ? 0 : 1;
}

// An array whose elements are intptr_t (no size flag); the others hold bytes,
// bits or 16-bit values, the same in every program.
static bool Gv_ArrayHoldsIntptr(int const arrayIdx)
{
    return !(aGameArrays[arrayIdx].flags & (GAMEARRAY_SIZE_MASK | GAMEARRAY_BITMAP));
}

// A per-actor variable in a newcomer's state: the sprites whose value is not
// the variable's default, and those values; every other sprite has the
// default. All of it, the same as the host's: a variable that a new sprite
// does not reset (GAMEVAR_NODEFAULT) keeps what the last one there left, and
// the newcomer must have that too. (It was all MAXSPRITES values of each:
// some 570 such variables in Ion Fury, 75 MB to pack, a quarter of a second
// that the host stood still for every newcomer.)
static void Gv_WriteActorValues(gamevar_t const &var, FILE *fil)
{
    static uint16_t which[MAXSPRITES];
    static int64_t values[MAXSPRITES];
    int32_t n = 0;
    if (var.pValues)
        for (int i = 0; i < MAXSPRITES; i++)
            if (var.pValues[i] != var.defaultValue)
            {
                which[n] = B_LITTLE16((uint16_t)i);
                values[n++] = B_LITTLE64((int64_t)var.pValues[i]);
            }
    int32_t const count = B_LITTLE32(n);
    dfwrite(&count, sizeof(count), 1, fil);
    if (n > 0)
    {
        dfwrite(which, sizeof(which[0]), n, fil);
        dfwrite(values, sizeof(values[0]), n, fil);
    }
}

static int Gv_ReadActorValues(gamevar_t &var, int fil)
{
    for (int i = 0; i < MAXSPRITES; i++)
        var.pValues[i] = var.defaultValue;
    int32_t n;
    if (kdfread(&n, sizeof(n), 1, fil) != 1) return 1;
    n = B_LITTLE32(n);
    if (n < 0 || n > MAXSPRITES) return 1;
    if (n == 0) return 0;
    static uint16_t which[MAXSPRITES];
    static int64_t values[MAXSPRITES];
    if (kdfread(which, sizeof(which[0]), n, fil) != n || kdfread(values, sizeof(values[0]), n, fil) != n) return 1;
    for (int k = 0; k < n; k++)
    {
        uint16_t const i = B_LITTLE16(which[k]);
        if (i >= MAXSPRITES) return 1;
        var.pValues[i] = (intptr_t)(int64_t)B_LITTLE64(values[k]);
    }
    return 0;
}

#pragma pack(push, 1)
struct gv_portableVar { int64_t value, defaultValue; uint32_t flags; char label[MAXVARLABEL]; };
struct gv_portableArray { int64_t size, flags; char label[MAXARRAYLABEL]; };
#pragma pack(pop)

static void Gv_WritePortable(FILE *fil)
{
    dfwrite(&g_gameVarCount, sizeof(g_gameVarCount), 1, fil);
    for (int i = 0; i < g_gameVarCount; i++)
    {
        auto const &var = aGameVars[i];
        gv_portableVar rec;
        Bmemset(&rec, 0, sizeof(rec));
        rec.value = B_LITTLE64((var.flags & GAMEVAR_USER_MASK) ? 0 : (int64_t)var.lValue);
        rec.defaultValue = B_LITTLE64((int64_t)var.defaultValue);
        rec.flags = B_LITTLE32((uint32_t)var.flags);
        if (var.szLabel)
            Bstrncpyz(rec.label, var.szLabel, sizeof(rec.label));
        dfwrite(&rec, sizeof(rec), 1, fil);
        if (var.flags & GAMEVAR_PERPLAYER)
            Gv_WriteInt64s(var.pValues, MAXPLAYERS, fil);
        else if (var.flags & GAMEVAR_PERACTOR)
            Gv_WriteActorValues(var, fil);
    }

    dfwrite(&g_gameArrayCount, sizeof(g_gameArrayCount), 1, fil);
    for (int i = 0; i < g_gameArrayCount; i++)
    {
        auto const &arr = aGameArrays[i];
        gv_portableArray rec;
        Bmemset(&rec, 0, sizeof(rec));
        rec.size = B_LITTLE64((int64_t)arr.size);
        rec.flags = B_LITTLE64((int64_t)arr.flags);
        if (arr.szLabel)
            Bstrncpyz(rec.label, arr.szLabel, sizeof(rec.label));
        dfwrite(&rec, sizeof(rec), 1, fil);
        if (Gv_ArrayHoldsIntptr(i))
            Gv_WriteInt64s(arr.pValues, (int)arr.size, fil);
        else
        {
            int32_t const allocSize = Gv_GetArrayAllocSize(i);
            if (allocSize > 0)
                dfwrite(arr.pValues, allocSize, 1, fil);
        }
    }
}

static int Gv_ReadPortable(int fil)
{
    if (kdfread(&g_gameVarCount, sizeof(g_gameVarCount), 1, fil) != 1) return 1;
    if ((unsigned)g_gameVarCount > MAXGAMEVARS) return 1;
    for (int i = 0; i < g_gameVarCount; i++)
    {
        gv_portableVar rec;
        if (kdfread(&rec, sizeof(rec), 1, fil) != 1) return 1;
        auto &var = aGameVars[i];
        var.flags = B_LITTLE32(rec.flags);
        var.lValue = (intptr_t)(int64_t)B_LITTLE64(rec.value);
        var.defaultValue = (intptr_t)(int64_t)B_LITTLE64(rec.defaultValue);
        if (!var.szLabel)
            var.szLabel = (char *)Xcalloc(MAXVARLABEL, sizeof(char));
        rec.label[MAXVARLABEL - 1] = 0;
        Bstrcpy(var.szLabel, rec.label);
        hash_add(&h_gamevars, var.szLabel, i, 1);

        if (var.flags & GAMEVAR_PERPLAYER)
        {
            var.pValues = (intptr_t *)Xaligned_alloc(PLAYER_VAR_ALIGNMENT, MAXPLAYERS * sizeof(intptr_t));
            if (Gv_ReadInt64s(var.pValues, MAXPLAYERS, fil)) return 1;
        }
        else if (var.flags & GAMEVAR_PERACTOR)
        {
            var.pValues = (intptr_t *)Xaligned_alloc(ACTOR_VAR_ALIGNMENT, MAXSPRITES * sizeof(intptr_t));
            if (Gv_ReadActorValues(var, fil)) return 1;
        }
    }

    if (kdfread(&g_gameArrayCount, sizeof(g_gameArrayCount), 1, fil) != 1) return 1;
    if ((unsigned)g_gameArrayCount > MAXGAMEARRAYS) return 1;
    for (int i = 0; i < g_gameArrayCount; i++)
    {
        gv_portableArray rec;
        if (kdfread(&rec, sizeof(rec), 1, fil) != 1) return 1;
        auto &arr = aGameArrays[i];
        int64_t const size = (int64_t)B_LITTLE64(rec.size);
        if (size < 0 || size > INT32_MAX) return 1;
        arr.size = (intptr_t)size;
        arr.flags = (uintptr_t)(uint64_t)B_LITTLE64(rec.flags);
        if (!arr.szLabel)
            arr.szLabel = (char *)Xcalloc(MAXARRAYLABEL, sizeof(char));
        rec.label[MAXARRAYLABEL - 1] = 0;
        Bstrcpy(arr.szLabel, rec.label);
        hash_add(&h_arrays, arr.szLabel, i, 1);

        // A system array's values live in the program (gotpic, tilesizx...):
        // they are read and dropped; Gv_RestoreOwnPointers points the array
        // back at this program's own.
        int32_t const allocSize = Gv_GetArrayAllocSize(i);
        intptr_t *values = nullptr;
        if (allocSize > 0)
        {
            values = (intptr_t *)Xaligned_alloc(ARRAY_ALIGNMENT, allocSize);
            Bmemset(values, 0, allocSize);
            int const bad = Gv_ArrayHoldsIntptr(i) ? Gv_ReadInt64s(values, (int)arr.size, fil)
                                                   : kdfread(values, allocSize, 1, fil) < 1;
            if (bad)
            {
                Xaligned_free(values);
                return 1;
            }
        }
        if (arr.flags & GAMEARRAY_SYSTEM)
        {
            if (values)
                Xaligned_free(values);
            arr.pValues = nullptr;
        }
        else
            arr.pValues = values;
    }
    return 0;
}

// NNBuild: the variables in a state that goes to players already in the
// match (g_dfStore: state sync and the state stream, glue/nnbstream.h), which
// they take several times a second.
//
// A late-join snapshot (above) writes every variable with its name and every
// per-actor variable as an array of MAXSPRITES values. Ion Fury has some 2000
// variables, 570 of them per-actor: 75 MB that every state carried, nearly all
// of it for sprites that do not exist, and a reader that freed and made
// every array and both name tables again for each state.
//
// A player in the match has the same variables in the same order (it runs
// the same scripts), so such a state holds values only:
//   rows, variables, per-player ones, per-actor ones, arrays  (5 x 32 bits)
//   rowOf[MAXSPRITES]     which row a sprite's values are in (-1: none)
//   every variable's own value (32 bits each; 0 for the other kinds)
//   the per-player variables: MAXPLAYERS values each
//   the per-actor variables: <rows> values each, by row
//   the arrays the scripts made: size, then the values
// all values as 32 bits (what a script's value is), the same for a 32-bit
// and a 64-bit program.
//
// Per-actor values are kept for the sprites that exist only. A sprite keeps
// its row for as long as it lives and a new one takes the lowest row free, so
// between two states only the rows of sprites that changed differ (the states
// go as differences). The values of sprites that do not exist stay as they
// are on the reading side: a sprite is given its defaults when it is made
// (A_ResetVars).
extern int32_t g_dfStore;
static int16_t gv_rowOf[MAXSPRITES];           // the writer's: sprite -> row, -1 none
static uint8_t gv_rowUsed[MAXSPRITES];
static int32_t gv_rowCount;                    // rows a state holds (it only grows until Gv_LiveRowsReset)
static bool    gv_rowsSet;
// The sprites that have a row and their rows, side by side: what every
// variable's values are gathered and put back by.
struct gv_live_run_t { int16_t sprite, row; int32_t count; };
// Hundreds of actors are allocated individually in Fury. Avoid an inner
// loop for each of those cells in each of the 553 actor variables. Longer
// runs are contiguous in both arrays and can be copied directly on wasm32.
static constexpr int gv_minRun = 4;
static gv_live_run_t gv_runs[MAXSPRITES / gv_minRun];
static int32_t gv_runCount;
struct gv_live_cell_t { int16_t sprite, row; };
static gv_live_cell_t gv_cells[MAXSPRITES];
static int32_t gv_cellCount;
struct gv_gap_t { int32_t row, count; };
static gv_gap_t gv_clear[64];
static int32_t gv_clearCount;
static int32_t *gv_liveBuf;                    // scratch
static size_t   gv_liveBufCount;

// A new level: the rows start again.
void Gv_LiveRowsReset(void) { gv_rowsSet = false; }

static void Gv_LiveRowsUpdate(void)
{
    if (!gv_rowsSet)
    {
        Bmemset(gv_rowOf, 0xff, sizeof(gv_rowOf));
        Bmemset(gv_rowUsed, 0, sizeof(gv_rowUsed));
        gv_rowCount = 0;
        gv_rowsSet = true;
    }
    for (int i = 0; i < MAXSPRITES; i++)
        if (sprite[i].statnum == MAXSTATUS && gv_rowOf[i] >= 0)
        {
            gv_rowUsed[gv_rowOf[i]] = 0;
            gv_rowOf[i] = -1;
        }
    int next = 0, high = -1;
    for (int i = 0; i < MAXSPRITES; i++)
    {
        if (sprite[i].statnum != MAXSTATUS && gv_rowOf[i] < 0)
        {
            while (gv_rowUsed[next])
                next++;
            gv_rowUsed[next] = 1;
            gv_rowOf[i] = (int16_t)next;
        }
        if (gv_rowOf[i] > high)
            high = gv_rowOf[i];
    }
    // With rows to spare (zeros, which take next to nothing in a packed state):
    // one row more moves all that is behind it, and nothing of a difference from
    // the state before is left.
    if (high + 1 > gv_rowCount)
        gv_rowCount = min((high + 1 + 512 + 1023) & ~1023, MAXSPRITES);
}

// A map's original sprites normally occupy long runs of consecutive rows.
// Find them once per snapshot. This keeps both inner loops contiguous across
// hundreds of per-actor variables without changing a byte of the wire format.
static void Gv_LiveRuns(int16_t const *rowOf)
{
    gv_runCount = gv_cellCount = 0;
    for (int i = 0; i < MAXSPRITES;)
    {
        int const start = i++;
        if (rowOf[start] < 0)
            continue;
        while (i < MAXSPRITES && rowOf[i] == rowOf[i-1] + 1)
            ++i;
        if (i - start >= gv_minRun)
            gv_runs[gv_runCount++] = { (int16_t)start, rowOf[start], i-start };
        else
            for (int j = start; j < i; ++j)
                gv_cells[gv_cellCount++] = { (int16_t)j, rowOf[j] };
    }

    // Only the unused rows must be zeroed. Most states have a single
    // gap at the end. Clear the whole column if it is heavily fragmented.
    gv_clearCount = 0;
    for (int i = 0; i < gv_rowCount;)
    {
        int const start = i++;
        if (gv_rowUsed[start])
            continue;
        if (gv_clearCount == (int)ARRAY_SIZE(gv_clear))
        {
            gv_clear[0] = { 0, gv_rowCount };
            gv_clearCount = 1;
            break;
        }
        while (i < gv_rowCount && !gv_rowUsed[i])
            ++i;
        gv_clear[gv_clearCount++] = { start, i-start };
    }
}

static int32_t *Gv_LiveBuf(size_t count)
{
    if (count > gv_liveBufCount)
    {
        gv_liveBufCount = count + count / 4 + 1024;
        gv_liveBuf = (int32_t *)Xrealloc(gv_liveBuf, gv_liveBufCount * sizeof(int32_t));
    }
    return gv_liveBuf;
}

static void Gv_LiveCounts(int32_t &perPlayer, int32_t &perActor)
{
    perPlayer = perActor = 0;
    for (int i = 0; i < g_gameVarCount; i++)
    {
        if (aGameVars[i].flags & GAMEVAR_PERPLAYER)
            perPlayer++;
        else if (aGameVars[i].flags & GAMEVAR_PERACTOR)
            perActor++;
    }
}

static void Gv_WriteLive(FILE *fil)
{
    // A speculative pass journals per-actor writes in place. Its private
    // checkpoint has no actor rows and must not change the stream's mapping.
    if (!g_localPredictionCheckpoint)
    {
        Gv_LiveRowsUpdate();
        Gv_LiveRuns(gv_rowOf);
    }
    int32_t perPlayer, perActor;
    Gv_LiveCounts(perPlayer, perActor);
    int32_t const rows = g_localPredictionCheckpoint ? 0 : gv_rowCount;
    int32_t const head[5] = { B_LITTLE32(rows), B_LITTLE32(g_gameVarCount), B_LITTLE32(perPlayer), B_LITTLE32(perActor),
                              B_LITTLE32(g_gameArrayCount) };
    dfwrite(head, sizeof(int32_t), 5, fil);
    if (!g_localPredictionCheckpoint)
        dfwrite(gv_rowOf, sizeof(int16_t), MAXSPRITES, fil);

    int32_t *buf = Gv_LiveBuf(g_gameVarCount);
    for (int i = 0; i < g_gameVarCount; i++)
        buf[i] = (aGameVars[i].flags & (GAMEVAR_USER_MASK | GAMEVAR_PTR_MASK)) ? 0 : B_LITTLE32((int32_t)aGameVars[i].lValue);
    dfwrite(buf, sizeof(int32_t), g_gameVarCount, fil);

    buf = Gv_LiveBuf((size_t)perPlayer * MAXPLAYERS);
    for (int i = 0, k = 0; i < g_gameVarCount; i++)
        if (aGameVars[i].flags & GAMEVAR_PERPLAYER)
        {
            for (int p = 0; p < MAXPLAYERS; p++)
                buf[k * MAXPLAYERS + p] = B_LITTLE32((int32_t)aGameVars[i].pValues[p]);
            k++;
        }
    dfwrite(buf, sizeof(int32_t), perPlayer * MAXPLAYERS, fil);

    size_t const cells = g_localPredictionCheckpoint ? 0 : (size_t)perActor * rows;   // (a run ahead's: gamevars.h)
    // Ion Fury's actor columns can span more than 12 MiB. Fill each column
    // in the outgoing block while it is hot, including zeros in vacant rows.
    // The block may start on any byte boundary.
    uint8_t *const direct = cells ? G_ReserveSaveBlock((int32_t)(cells * sizeof(int32_t))) : nullptr;
    uint8_t *const actors = direct ? direct : (uint8_t *)Gv_LiveBuf(cells);
    for (int i = 0, k = 0; cells && i < g_gameVarCount; i++)
        if ((aGameVars[i].flags & GAMEVAR_USER_MASK) == GAMEVAR_PERACTOR)
        {
            uint8_t *const col = actors + (size_t)k * rows * sizeof(int32_t);
            for (int n = 0; n < gv_clearCount; ++n)
                Bmemset(col + gv_clear[n].row * sizeof(int32_t), 0, gv_clear[n].count * sizeof(int32_t));
            intptr_t const *const values = aGameVars[i].pValues;
            for (int n = 0; n < gv_runCount; ++n)
            {
                auto const run = gv_runs[n];
                auto const src = values + run.sprite;
                auto const dst = col + run.row * sizeof(int32_t);
                if (B_LITTLE_ENDIAN && sizeof(intptr_t) == sizeof(int32_t))
                    memcpy(dst, src, run.count * sizeof(int32_t));
                else
                    for (int j = 0; j < run.count; ++j)
                    {
                        int32_t const v = B_LITTLE32((int32_t)src[j]);
                        memcpy(dst + j * sizeof(v), &v, sizeof(v));
                    }
            }
            for (int n = 0; n < gv_cellCount; ++n)
            {
                auto const cell = gv_cells[n];
                int32_t const v = B_LITTLE32((int32_t)values[cell.sprite]);
                memcpy(col + cell.row * sizeof(v), &v, sizeof(v));
            }
            k++;
        }
    if (cells && !direct)
        dfwrite(actors, sizeof(int32_t), (int)cells, fil);

    for (int i = 0; i < g_gameArrayCount; i++)
    {
        auto const &arr = aGameArrays[i];
        if (arr.flags & GAMEARRAY_SYSTEM)
            continue;   // its values live in the program
        int32_t const size = B_LITTLE32((int32_t)arr.size);
        dfwrite(&size, sizeof(size), 1, fil);
        int32_t const bytes = (int32_t)Gv_GetArrayAllocSize(i);
        if (bytes <= 0 || !arr.pValues)
            continue;
        if (Gv_ArrayHoldsIntptr(i))
        {
            int const n = bytes / (int)sizeof(intptr_t);
            buf = Gv_LiveBuf(n);
            for (int j = 0; j < n; j++)
                buf[j] = B_LITTLE32((int32_t)arr.pValues[j]);
            dfwrite(buf, sizeof(int32_t), n, fil);
        }
        else
            dfwrite(arr.pValues, bytes, 1, fil);
    }
}

// StrikerDM creates these parameters in the actor's first tick. An actor
// introduced by a snapshot skips that tick locally. Keep its authored scale
// parameters, but never import the host's render clock (zero on dedicated
// servers) or restart the player's other NOMULTI variables.
static struct
{
    int clock, flags, start, lifetime, from, to;

    void bind()
    {
        auto find = [](char const *name, unsigned flags) {
            int const i = hash_find(&h_gamevars, name);
            unsigned const mask = GAMEVAR_USER_MASK | GAMEVAR_PTR_MASK | GAMEVAR_NOMULTI;
            if ((unsigned)i >= (unsigned)g_gameVarCount || (aGameVars[i].flags & mask) != flags)
                return -1;
            return (flags & GAMEVAR_PERACTOR) && !aGameVars[i].pValues ? -1 : i;
        };
        unsigned const local = GAMEVAR_PERACTOR | GAMEVAR_NOMULTI;
        clock = find("ANIMATE_CLOCK", GAMEVAR_NOMULTI);
        flags = find("ANIMATE_FLAGS", GAMEVAR_PERACTOR);
        start = find("ANIMATE_STARTCLOCK", local);
        lifetime = find("ANIMATE_LIFETIME", local);
        from = find("ANIMATE_STARTSIZE", local);
        to = find("ANIMATE_ENDSIZE", local);
        if (flags < 0 || start < 0 || lifetime < 0 || from < 0 || to < 0)
            clock = -1;
    }

    bool spawnParameter(int i) const { return clock >= 0 && (i == lifetime || i == from || i == to); }
} gv_fx = { -1, -1, -1, -1, -1, -1 };

Gv_EffectClock::Gv_EffectClock(int i, int ratio)
{
    // Scale-only effects (including the rail trail and plasma impact)
    // start at actor count zero. Use the same tick and interpolation as
    // the displayed sprite, even after a stall, replay or slot reuse.
    constexpr int scaleOnly = 2;  // ANIMATE_FLAG_SCALE
    if (gv_fx.clock < 0 || ud.multimode < 2 || (unsigned)i >= MAXSPRITES ||
        aGameVars[gv_fx.flags].pValues[i] != scaleOnly || aGameVars[gv_fx.lifetime].pValues[i] <= 0)
        return;
    int const count = actor[i].t_data[0];
    uint32_t const elapsed = count > 0
        ? uint32_t(count - 1) * TICSPERFRAME + mulscale16(TICSPERFRAME, clamp(ratio, 0, 65536)) : 0;
    start = &aGameVars[gv_fx.start].pValues[i];
    saved = *start;
    *start = (int32_t)(uint32_t(aGameVars[gv_fx.clock].lValue) - elapsed);
}

// 1: the state does not fit this program's variables (another script, or a
// state that is damaged).
static int Gv_ReadLive(int fil)
{
    int32_t head[5];
    if (kdfread(head, sizeof(int32_t), 5, fil) != 5) return 1;
    int32_t const rows = B_LITTLE32(head[0]);
    int32_t perPlayer, perActor;
    Gv_LiveCounts(perPlayer, perActor);
    if (rows < 0 || rows > MAXSPRITES || B_LITTLE32(head[1]) != g_gameVarCount || B_LITTLE32(head[2]) != perPlayer
        || B_LITTLE32(head[3]) != perActor || B_LITTLE32(head[4]) != g_gameArrayCount)
        return 1;
    if (!g_localPredictionCheckpoint)
    {
        static int16_t rowOf[MAXSPRITES];
        if (kdfread(rowOf, sizeof(int16_t), MAXSPRITES, fil) != MAXSPRITES) return 1;
        for (int i = 0; i < MAXSPRITES; i++)
        {
            rowOf[i] = B_LITTLE16(rowOf[i]);
            if (rowOf[i] >= rows) return 1;
        }
        // A state this computer writes after it has the same rows.
        Bmemcpy(gv_rowOf, rowOf, sizeof(gv_rowOf));
        Bmemset(gv_rowUsed, 0, sizeof(gv_rowUsed));
        for (auto const row : gv_rowOf)
            if (row >= 0)
                gv_rowUsed[row] = 1;
        gv_rowCount = rows;
        Gv_LiveRuns(gv_rowOf);
        gv_rowsSet = true;
    }

    // A mod's NOMULTI variables belong to this client. For example, Duke64
    // starts sliding its HUD into view on the first frame. A dedicated host
    // never draws it and would restart that clock with every state. Consume
    // the same columns for wire compatibility, including with older hosts.
    // Our own prediction checkpoint still has to undo speculative writes.
    auto const localMask = g_localPredictionCheckpoint ? 0u : (unsigned)GAMEVAR_NOMULTI;
    int32_t *buf = Gv_LiveBuf(g_gameVarCount);
    if (kdfread(buf, sizeof(int32_t), g_gameVarCount, fil) != g_gameVarCount) return 1;
    for (int i = 0; i < g_gameVarCount; i++)
        if (!(aGameVars[i].flags & (GAMEVAR_USER_MASK | GAMEVAR_PTR_MASK | localMask)))
            aGameVars[i].lValue = (intptr_t)(int32_t)B_LITTLE32(buf[i]);

    buf = Gv_LiveBuf((size_t)perPlayer * MAXPLAYERS);
    if (kdfread(buf, sizeof(int32_t), perPlayer * MAXPLAYERS, fil) != perPlayer * MAXPLAYERS) return 1;
    for (int i = 0, k = 0; i < g_gameVarCount; i++)
        if (aGameVars[i].flags & GAMEVAR_PERPLAYER)
        {
            if (aGameVars[i].pValues && !(aGameVars[i].flags & localMask))
                for (int p = 0; p < MAXPLAYERS; p++)
                    aGameVars[i].pValues[p] = (intptr_t)(int32_t)B_LITTLE32(buf[k * MAXPLAYERS + p]);
            k++;
        }

    // A run ahead's state (gamevars.h): its ticks' writes taken back instead.
    size_t const cells = g_localPredictionCheckpoint ? 0 : (size_t)perActor * rows;
    if (!cells)
        Gv_AheadUndo();
    uint8_t const *actors = cells ? G_ReadSaveBlock(fil, (int32_t)(cells * sizeof(int32_t))) : nullptr;
    if (cells && !actors)
    {
        buf = Gv_LiveBuf(cells);
        if (kdfread(buf, sizeof(int32_t), (int)cells, fil) != (int)cells) return 1;
        actors = (uint8_t const *)buf;
    }
    for (int i = 0, k = 0; cells && i < g_gameVarCount; i++)
        if ((aGameVars[i].flags & GAMEVAR_USER_MASK) == GAMEVAR_PERACTOR)
        {
            uint8_t const *const col = actors + (size_t)k * rows * sizeof(int32_t);
            intptr_t *const values = aGameVars[i].pValues;
            if (values && (!(aGameVars[i].flags & localMask) || gv_fx.spawnParameter(i)))
            {
                for (int n = 0; n < gv_runCount; ++n)
                {
                    auto const run = gv_runs[n];
                    auto const src = col + run.row * sizeof(int32_t);
                    auto const dst = values + run.sprite;
                    if (B_LITTLE_ENDIAN && sizeof(intptr_t) == sizeof(int32_t))
                        memcpy(dst, src, run.count * sizeof(int32_t));
                    else
                        for (int j = 0; j < run.count; ++j)
                        {
                            int32_t v;
                            memcpy(&v, src + j * sizeof(v), sizeof(v));
                            dst[j] = (intptr_t)(int32_t)B_LITTLE32(v);
                        }
                }
                for (int n = 0; n < gv_cellCount; ++n)
                {
                    auto const cell = gv_cells[n];
                    int32_t v;
                    memcpy(&v, col + cell.row * sizeof(v), sizeof(v));
                    values[cell.sprite] = (intptr_t)(int32_t)B_LITTLE32(v);
                }
            }
            k++;
        }

    for (int i = 0; i < g_gameArrayCount; i++)
    {
        auto &arr = aGameArrays[i];
        if (arr.flags & GAMEARRAY_SYSTEM)
            continue;
        int32_t size;
        if (kdfread(&size, sizeof(size), 1, fil) != 1) return 1;
        size = B_LITTLE32(size);
        if (size < 0) return 1;
        if ((intptr_t)size != arr.size)
        {
            // The host's scripts gave it another size since (resizearray).
            if (arr.flags & GAMEARRAY_ALLOCATED)
                ALIGNED_FREE_AND_NULL(arr.pValues);
            arr.size = size;
            size_t const bytes = Gv_GetArrayAllocSize(i);
            arr.pValues = bytes ? (intptr_t *)Xaligned_alloc(ARRAY_ALIGNMENT, bytes) : nullptr;
            if (bytes)
                Bmemset(arr.pValues, 0, bytes);
            arr.flags |= GAMEARRAY_ALLOCATED;
        }
        int32_t const bytes = (int32_t)Gv_GetArrayAllocSize(i);
        if (bytes <= 0 || !arr.pValues)
            continue;
        if (Gv_ArrayHoldsIntptr(i))
        {
            int const n = bytes / (int)sizeof(intptr_t);
            buf = Gv_LiveBuf(n);
            if (kdfread(buf, sizeof(int32_t), n, fil) != n) return 1;
            for (int j = 0; j < n; j++)
                arr.pValues[j] = (intptr_t)(int32_t)B_LITTLE32(buf[j]);
        }
        else if (kdfread(arr.pValues, bytes, 1, fil) < 1)
            return 1;
    }
    return 0;
}

int Gv_ReadSave(int fil, bool lateJoinSnapshot)
{
    int i;
    intptr_t l;
    char savedstate[MAXVOLUMES*MAXLEVELS];
    mapstate_t *discardMapState = nullptr;
    intptr_t *discardValues = nullptr;

    Bmemset(&savedstate,0,sizeof(savedstate));

    //     AddLog("Reading gamevars from savegame");

    // A state for a player in the match: values only, the variables stay.
    if (lateJoinSnapshot && g_dfStore && !g_netStateWhole)
    {
        if (!Gv_ReadLive(fil))
            return 0;
        LOG_F(ERROR, "State sync: the host's state does not fit this game's script variables");
        return 1;
    }

    int numOwnVars, numOwnArrays;
    gv_ownPointer *ownVars = Gv_KeepOwnPointers(numOwnVars, false);
    gv_ownPointer *ownArrays = Gv_KeepOwnPointers(numOwnArrays, true);

    Gv_FreeMapStates();
    Gv_Free(); // nuke 'em from orbit, it's the only way to be sure...

    //  Bsprintf(g_szBuf,"CP:%s %d",__FILE__,__LINE__);
    //  AddLog(g_szBuf);

    if (lateJoinSnapshot)
    {
        if (Gv_ReadPortable(fil)) goto corrupt;
    }
    else
    {
    if (kdfread(&g_gameVarCount,sizeof(g_gameVarCount),1,fil) != 1) goto corrupt;
    if ((unsigned)g_gameVarCount > MAXGAMEVARS) goto corrupt;
    for (i=0;i<g_gameVarCount;i++)
    {
        if (kdfread(&(aGameVars[i]),sizeof(gamevar_t),1,fil) != 1) goto corrupt;
        aGameVars[i].szLabel=(char*)Xcalloc(MAXVARLABEL,sizeof(char));
        if (kdfread(aGameVars[i].szLabel,sizeof(char) * MAXVARLABEL, 1, fil) != 1) goto corrupt;
        hash_add(&h_gamevars,aGameVars[i].szLabel,i, 1);

        if (aGameVars[i].flags & GAMEVAR_PERPLAYER)
        {
            aGameVars[i].pValues=(intptr_t*)Xcalloc(MAXPLAYERS, sizeof(intptr_t));
            if (kdfread(aGameVars[i].pValues,sizeof(intptr_t) * MAXPLAYERS, 1, fil) != 1) goto corrupt;
        }
        else if (aGameVars[i].flags & GAMEVAR_PERACTOR)
        {
            aGameVars[i].pValues= (intptr_t*)Xcalloc(MAXSPRITES, sizeof(intptr_t));
            if (kdfread(&aGameVars[i].pValues[0],sizeof(intptr_t), MAXSPRITES, fil) != MAXSPRITES) goto corrupt;
        }
    }
    if (kdfread(&g_gameArrayCount,sizeof(g_gameArrayCount),1,fil) != 1) goto corrupt;
    if ((unsigned)g_gameArrayCount > MAXGAMEARRAYS) goto corrupt;
    for (i=0;i<g_gameArrayCount;i++)
    {
        if (kdfread(&(aGameArrays[i]),sizeof(gamearray_t),1,fil) != 1) goto corrupt;
        aGameArrays[i].szLabel=(char*)Xcalloc(MAXARRAYLABEL,sizeof(char));
        if (kdfread(aGameArrays[i].szLabel,sizeof(char) * MAXARRAYLABEL, 1, fil) != 1) goto corrupt;
        hash_add(&h_arrays,aGameArrays[i].szLabel,i, 1);

        int32_t arrayAllocSize = Gv_GetArrayAllocSize(i);
        if (arrayAllocSize > 0)
        {
            aGameArrays[i].pValues=(intptr_t*)Xcalloc(arrayAllocSize, 1);
            if (kdfread(aGameArrays[i].pValues, arrayAllocSize, 1, fil) < 1) goto corrupt;
        }
    }
    }
    //  Bsprintf(g_szBuf,"CP:%s %d",__FILE__,__LINE__);
    //  AddLog(g_szBuf);

    if (kdfread(&savedstate[0],sizeof(savedstate),1,fil) != 1) goto corrupt;

    for (i=0;i<(MAXVOLUMES*MAXLEVELS);i++)
    {
        if (savedstate[i])
        {
            if (lateJoinSnapshot)
            {
                // Late-join snapshots synchronize the active world. Cached
                // interlevel map states contain host-process pointers and are
                // not needed for joining the current level, so consume and
                // discard them while preserving save-stream alignment.
                if (!discardMapState)
                    discardMapState = (mapstate_t*)Xmalloc(sizeof(mapstate_t));
                if (!discardValues)
                    discardValues = (intptr_t*)Xmalloc(sizeof(intptr_t) * MAXSPRITES);
                if (Gv_ReadMapStatePayload(fil, discardMapState, discardValues))
                    goto corrupt;
            }
            else
            {
                g_mapInfo[i].savedstate = (mapstate_t*)Xcalloc(1,sizeof(mapstate_t));
                if (Gv_ReadMapStatePayload(fil, g_mapInfo[i].savedstate, nullptr))
                    goto corrupt;
            }
        }
    }

    if (lateJoinSnapshot)
    {
        int32_t l32;
        if (kdfread(&l32,sizeof(l32),1,fil) != 1) goto corrupt;
        l = l32;
    }
    else if (kdfread(&l,sizeof(l),1,fil) != 1) goto corrupt;
    if ((unsigned long)l >= sizeof(g_szBuf)) goto corrupt;
    if (kdfread(g_szBuf,l,1,fil) != 1) goto corrupt;
    g_szBuf[l]=0;
    OSD_Printf("%s\n",g_szBuf);

    //  Bsprintf(g_szBuf,"CP:%s %d",__FILE__,__LINE__);
    //  AddLog(g_szBuf);

    Gv_InitWeaponPointers();

    //  Bsprintf(g_szBuf,"CP:%s %d",__FILE__,__LINE__);
    //  AddLog(g_szBuf);
    // Restore local addresses before binding variables that depend on the
    // loaded match. Otherwise gametype_flags points at the previous mode
    // and a late joiner's scripts can target allies in co-op or team play.
    Gv_RestoreOwnPointers(ownVars, numOwnVars, ownArrays, numOwnArrays);
    Gv_RefreshPointers();
    Gv_MakeEachPlayerVars();
    Gv_MakeEachPlayerArrays();
    Gv_FreeOwnPointers(ownVars, numOwnVars);
    Gv_FreeOwnPointers(ownArrays, numOwnArrays);
    DO_FREE_AND_NULL(discardMapState);
    DO_FREE_AND_NULL(discardValues);
#if 0
    {
        FILE *fp;
        AddLog("Dumping Vars...");
        fp=fopen("xxx.txt","w");
        if (fp)
        {
            Gv_DumpValues(fp);
            fclose(fp);
        }
        AddLog("Done Dumping...");
    }
#endif
    return(0);
corrupt:
    Gv_FreeOwnPointers(ownVars, numOwnVars);
    Gv_FreeOwnPointers(ownArrays, numOwnArrays);
    DO_FREE_AND_NULL(discardMapState);
    DO_FREE_AND_NULL(discardValues);
    if (lateJoinSnapshot)
        LOG_F(ERROR, "Late join gamevars: corrupt or unsupported gamevar block");
    return(1);
}

void Gv_WriteSave(FILE *fil, bool lateJoinSnapshot)
{
    int i, j;
    intptr_t l;
    char savedstate[MAXVOLUMES*MAXLEVELS];

    Bmemset(&savedstate,0,sizeof(savedstate));

    //   AddLog("Saving Game Vars to File");
    if (lateJoinSnapshot && g_dfStore && !g_netStateWhole)
    {
        Gv_WriteLive(fil);   // for a player in the match: values only
        return;
    }
    if (lateJoinSnapshot)
        Gv_WritePortable(fil);
    else
    {
    dfwrite(&g_gameVarCount,sizeof(g_gameVarCount),1,fil);

    for (i=0;i<g_gameVarCount;i++)
    {
        dfwrite(&(aGameVars[i]),sizeof(gamevar_t),1,fil);
        dfwrite(aGameVars[i].szLabel,sizeof(char) * MAXVARLABEL, 1, fil);

        if (aGameVars[i].flags & GAMEVAR_PERPLAYER)
        {
            //Bsprintf(g_szBuf,"Writing value array for %s (%d)",aGameVars[i].szLabel,sizeof(int) * MAXPLAYERS);
            //AddLog(g_szBuf);
            dfwrite(aGameVars[i].pValues,sizeof(intptr_t) * MAXPLAYERS, 1, fil);
        }
        else if (aGameVars[i].flags & GAMEVAR_PERACTOR)
        {
            //Bsprintf(g_szBuf,"Writing value array for %s (%d)",aGameVars[i].szLabel,sizeof(int) * MAXSPRITES);
            //AddLog(g_szBuf);
            dfwrite(&aGameVars[i].pValues[0],sizeof(intptr_t), MAXSPRITES, fil);
        }
    }

    dfwrite(&g_gameArrayCount,sizeof(g_gameArrayCount),1,fil);

    for (i=0;i<g_gameArrayCount;i++)
    {
        dfwrite(&(aGameArrays[i]),sizeof(gamearray_t),1,fil);
        dfwrite(aGameArrays[i].szLabel,sizeof(char) * MAXARRAYLABEL, 1, fil);
        int32_t arrayAllocSize = Gv_GetArrayAllocSize(i);
        if (arrayAllocSize > 0)
            dfwrite(aGameArrays[i].pValues, arrayAllocSize, 1, fil);
    }
    }

    // The saved states of levels left hold the host's pointers; a late join
    // needs only the level being played.
    bool const skipMapStates = lateJoinSnapshot;

    if (!skipMapStates)
        for (i=0;i<(MAXVOLUMES*MAXLEVELS);i++)
            if (g_mapInfo[i].savedstate != NULL)
                savedstate[i] = 1;

    dfwrite(&savedstate[0],sizeof(savedstate),1,fil);

    if (!skipMapStates)
        for (i=0;i<(MAXVOLUMES*MAXLEVELS);i++)
            if (g_mapInfo[i].savedstate)
            {
                dfwrite(g_mapInfo[i].savedstate,sizeof(mapstate_t),1,fil);
                for (j=0;j<g_gameVarCount;j++)
                {
                    if (aGameVars[j].flags & GAMEVAR_NORESET) continue;
                    if (aGameVars[j].flags & GAMEVAR_PERPLAYER)
                    {
                        dfwrite(&g_mapInfo[i].savedstate->vars[j][0],sizeof(intptr_t) * MAXPLAYERS, 1, fil);
                    }
                    else if (aGameVars[j].flags & GAMEVAR_PERACTOR)
                    {
                        dfwrite(&g_mapInfo[i].savedstate->vars[j][0],sizeof(intptr_t) * MAXSPRITES, 1, fil);
                    }
                }
            }

    Bsprintf(g_szBuf,"EOF: EDuke32");
    l=strlen(g_szBuf);
    if (lateJoinSnapshot)
    {
        int32_t const l32 = (int32_t)l;
        dfwrite(&l32,sizeof(l32),1,fil);
    }
    else
        dfwrite(&l,sizeof(l),1,fil);
    dfwrite(g_szBuf,l,1,fil);
}

void Gv_DumpValues(void)
{
    int i;

    OSD_Printf("// Current Game Definitions\n\n");

    for (i=0;i<g_gameVarCount;i++)
    {
        if (aGameVars[i].flags & (GAMEVAR_SECRET))
            continue; // do nothing...

        OSD_Printf("gamevar %s ",aGameVars[i].szLabel);

        if (aGameVars[i].flags & (GAMEVAR_INT32PTR))
            OSD_Printf("%d",*((int*)aGameVars[i].lValue));
        else if (aGameVars[i].flags & (GAMEVAR_INT16PTR))
            OSD_Printf("%d",*((short*)aGameVars[i].lValue));
        else if (aGameVars[i].flags & (GAMEVAR_INT8PTR))
            OSD_Printf("%d",*((char*)aGameVars[i].lValue));
        else
            OSD_Printf("%" PRIdPTR "",aGameVars[i].lValue);
        if (aGameVars[i].flags & (GAMEVAR_PERPLAYER))
            OSD_Printf(" GAMEVAR_PERPLAYER");
        else if (aGameVars[i].flags & (GAMEVAR_PERACTOR))
            OSD_Printf(" GAMEVAR_PERACTOR");
        else
            OSD_Printf(" %d",aGameVars[i].flags & (GAMEVAR_USER_MASK));
        OSD_Printf(" // ");
        if (aGameVars[i].flags & (GAMEVAR_SYSTEM))
            OSD_Printf(" (system)");
        if (aGameVars[i].flags & (GAMEVAR_PTR_MASK))
            OSD_Printf(" (pointer)");
        if (aGameVars[i].flags & (GAMEVAR_READONLY))
            OSD_Printf(" (read only)");
        OSD_Printf("\n");
    }
    OSD_Printf("\n// end of game definitions\n");
}

void Gv_ResetVars(void) /* this is called during a new game and nowhere else */
{
    Gv_Free();

    for (auto& aGameVar : aGameVars)
    {
        if (aGameVar.szLabel != NULL)
            Gv_NewVar(aGameVar.szLabel, (aGameVar.flags & GAMEVAR_NODEFAULT) ? aGameVar.lValue : aGameVar.defaultValue, aGameVar.flags);
    }

    for (auto& aGameArray : aGameArrays)
    {
        if (aGameArray.szLabel != NULL && aGameArray.flags & GAMEARRAY_RESET)
            Gv_NewArray(aGameArray.szLabel, aGameArray.pValues, aGameArray.size, aGameArray.flags);
    }
}

unsigned __fastcall Gv_GetArrayElementSize(int const arrayIdx)
{
    int typeSize = 0;

    switch (aGameArrays[arrayIdx].flags & GAMEARRAY_SIZE_MASK)
    {
        case 0: typeSize = sizeof(uintptr_t); break;
        case GAMEARRAY_INT8: typeSize = sizeof(uint8_t); break;
        case GAMEARRAY_INT16: typeSize = sizeof(uint16_t); break;
    }

    return typeSize;
}

void Gv_NewArray(const char* pszLabel, void* arrayptr, intptr_t asize, uint32_t flags)
{
    Bassert(asize >= 0);

    if (EDUKE32_PREDICT_FALSE(g_gameArrayCount >= MAXGAMEARRAYS))
    {
        g_errorCnt++;
        C_ReportError(-1);
        LOG_F(ERROR, "%s:%d: too many arrays defined!", g_scriptFileName, g_lineNumber);
        return;
    }

    if (EDUKE32_PREDICT_FALSE(Bstrlen(pszLabel) > (MAXARRAYLABEL - 1)))
    {
        g_errorCnt++;
        C_ReportError(-1);
        LOG_F(ERROR, "%s:%d: array name '%s' exceeds limit of %d characters.", g_scriptFileName, g_lineNumber, pszLabel, MAXARRAYLABEL);
        return;
    }

    int32_t i = hash_find(&h_arrays, pszLabel);

    if (EDUKE32_PREDICT_FALSE(i >= 0 && !(aGameArrays[i].flags & GAMEARRAY_RESET)))
    {
        // found it it's a duplicate in error

        g_warningCnt++;
        C_ReportError(WARNING_DUPLICATEDEFINITION);
        return;
    }

    i = g_gameArrayCount;

    if (aGameArrays[i].szLabel == NULL)
        aGameArrays[i].szLabel = (char*)Xcalloc(MAXVARLABEL, sizeof(uint8_t));

    if (aGameArrays[i].szLabel != pszLabel)
        Bstrcpy(aGameArrays[i].szLabel, pszLabel);

    aGameArrays[i].flags = flags & ~GAMEARRAY_RESET;
    aGameArrays[i].size = asize;
    // (Gv_ResetVars makes it again from the whole size and the flag.)
    if (FURY && !arrayptr && !(flags & (GAMEARRAY_SYSTEM | GAMEARRAY_VARSIZE | GAMEARRAY_BITMAP | GAMEARRAY_EACHPLAYER)) && asize > 0 && Gv_EachPlayerArray(pszLabel))
    {
        aGameArrays[i].flags |= GAMEARRAY_EACHPLAYER;
        aGameArrays[i].size = asize * (MAXPLAYERS + 1);
    }

    if (arrayptr)
        aGameArrays[i].pValues = (intptr_t*)arrayptr;
    else if (!(aGameArrays[i].flags & GAMEARRAY_SYSTEM))
    {
        if (aGameArrays[i].flags & GAMEARRAY_ALLOCATED)
            ALIGNED_FREE_AND_NULL(aGameArrays[i].pValues);

        int const allocSize = Gv_GetArrayAllocSize(i);

        aGameArrays[i].flags |= GAMEARRAY_ALLOCATED;
        if (allocSize > 0)
        {
            aGameArrays[i].pValues = (intptr_t*)Xaligned_alloc(ARRAY_ALIGNMENT, allocSize);
            Bmemset(aGameArrays[i].pValues, 0, allocSize);
        }
        else
        {
            aGameArrays[i].pValues = nullptr;
        }
    }

    g_gameArrayCount++;
    hash_add(&h_arrays, aGameArrays[i].szLabel, i, 1);
}

void Gv_NewVar(const char* pszLabel, intptr_t lValue, uint32_t dwFlags)
{
    if (EDUKE32_PREDICT_FALSE(g_gameVarCount >= MAXGAMEVARS))
    {
        g_errorCnt++;
        C_ReportError(-1);
        LOG_F(ERROR, "%s:%d: too many gamevars defined!", g_scriptFileName, g_lineNumber);
        return;
    }

    if (EDUKE32_PREDICT_FALSE(Bstrlen(pszLabel) > (MAXVARLABEL - 1)))
    {
        g_errorCnt++;
        C_ReportError(-1);
        LOG_F(ERROR, "%s:%d: variable name '%s' exceeds limit of %d characters.", g_scriptFileName, g_lineNumber, pszLabel, MAXVARLABEL);
        return;
    }

    int gV = hash_find(&h_gamevars, pszLabel);

    if (gV >= 0 && !(aGameVars[gV].flags & GAMEVAR_RESET))
    {
        // found it...
        if (EDUKE32_PREDICT_FALSE(aGameVars[gV].flags & (GAMEVAR_PTR_MASK)))
        {
            C_ReportError(-1);
            LOG_F(WARNING, "%s:%d: cannot redefine internal gamevar '%s'.", g_scriptFileName, g_lineNumber, label + (g_labelCnt << 6));
            return;
        }
        else if (EDUKE32_PREDICT_FALSE(!(aGameVars[gV].flags & GAMEVAR_SYSTEM)))
        {
            // it's a duplicate in error
            g_warningCnt++;
            C_ReportError(WARNING_DUPLICATEDEFINITION);
            return;
        }
    }

    if (gV == -1)
        gV = g_gameVarCount;

    auto& newVar = aGameVars[gV];

    if (FURY && !(dwFlags & (GAMEVAR_USER_MASK | GAMEVAR_PTR_MASK | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL))
        && (newVar.flags & GAMEVAR_SYSTEM) == 0 && Gv_EachPlayerVar(pszLabel))
        dwFlags |= GAMEVAR_PERPLAYER | GAMEVAR_EACHPLAYER;

    // If it's a user gamevar...
    if ((newVar.flags & GAMEVAR_SYSTEM) == 0)
    {
        // Allocate and set its label
        if (newVar.szLabel == NULL)
            newVar.szLabel = (char*)Xcalloc(MAXVARLABEL, sizeof(uint8_t));

        if (newVar.szLabel != pszLabel)
            Bstrcpy(newVar.szLabel, pszLabel);

        // and the flags
        newVar.flags = dwFlags;

        // only free if per-{actor,player}
        if (newVar.flags & GAMEVAR_USER_MASK)
            ALIGNED_FREE_AND_NULL(newVar.pValues);
    }

    // if existing is system, they only get to change default value....
    newVar.defaultValue = lValue;
    newVar.flags &= ~GAMEVAR_RESET;

    if (gV == g_gameVarCount)
    {
        // we're adding a new one.
        hash_add(&h_gamevars, newVar.szLabel, g_gameVarCount++, 0);
    }

    // Set initial values. (Or, override values for system gamevars.)
    if (newVar.flags & GAMEVAR_PERPLAYER)
    {
        if (!newVar.pValues)
        {
            newVar.pValues = (intptr_t*)Xaligned_alloc(PLAYER_VAR_ALIGNMENT, MAXPLAYERS * sizeof(intptr_t));
            Bmemset(newVar.pValues, 0, MAXPLAYERS * sizeof(intptr_t));
        }
        for (bssize_t j = MAXPLAYERS - 1; j >= 0; --j)
            newVar.pValues[j] = lValue;
        //        std::fill_n(newVar.pValues, MAXPLAYERS, lValue);
    }
    else if (newVar.flags & GAMEVAR_PERACTOR)
    {
        if (!newVar.pValues)
        {
            newVar.pValues = (intptr_t*)Xaligned_alloc(ACTOR_VAR_ALIGNMENT, MAXSPRITES * sizeof(intptr_t));
            Bmemset(newVar.pValues, 0, MAXSPRITES * sizeof(intptr_t));
        }
        for (bssize_t j = MAXSPRITES - 1; j >= 0; --j)
            newVar.pValues[j] = lValue;
    }
    else newVar.lValue = lValue;
}

void A_ResetVars(int iActor)
{
    int i=(MAXGAMEVARS-1);
    for (;i>=0;i--)
        if ((aGameVars[i].flags & GAMEVAR_PERACTOR) && !(aGameVars[i].flags & GAMEVAR_NODEFAULT))
        {
            GV_ACTOR_WRITE(i, iActor);
            aGameVars[i].pValues[iActor]=aGameVars[i].defaultValue;
        }
}

static int Gv_GetVarIndex(const char *szGameLabel)
{
    int i = hash_find(&h_gamevars,szGameLabel);
    if (i == -1)
    {
        OSD_Printf(OSD_ERROR "Gv_GetVarDataPtr(): INTERNAL ERROR: couldn't find gamevar %s!\n",szGameLabel);
        return 0;
    }
    return i;
}

static int Gv_GetArrayIndex(const char* szArrayLabel)
{
    int const arrayIdx = hash_find(&h_arrays, szArrayLabel);

    if (EDUKE32_PREDICT_FALSE((unsigned)arrayIdx >= MAXGAMEARRAYS))
        return -1;

    return arrayIdx;
}

// An element of a script's array by its name, or <def> when there is no such
// array or element.
int Gv_GetArrayValueByLabel(const char *label, int index, int def)
{
    int const id = Gv_GetArrayIndex(label);
    if (id < 0 || !aGameArrays[id].pValues || (unsigned)index >= (unsigned)Gv_ArrayScriptSize(id))
        return def;
    return Gv_GetArrayValue(id, index);
}

size_t __fastcall Gv_GetArrayAllocSizeForCount(int const arrayIdx, size_t const count)
{
    if (aGameArrays[arrayIdx].flags & GAMEARRAY_BITMAP)
        return (count + 7) >> 3;

    return count * Gv_GetArrayElementSize(arrayIdx);
}

size_t __fastcall Gv_GetArrayCountForAllocSize(int const arrayIdx, size_t const filelength)
{
    if (aGameArrays[arrayIdx].flags & GAMEARRAY_BITMAP)
        return filelength << 3;

    size_t const elementSize = Gv_GetArrayElementSize(arrayIdx);
    size_t const denominator = min(elementSize, sizeof(uint32_t));

    Bassert(denominator);

    return tabledivide64(filelength + denominator - 1, denominator);
}

#define CHECK_INDEX(range)                                              \
    if (EDUKE32_PREDICT_FALSE((unsigned)arrayIndex >= (unsigned)range)) \
    {                                                                   \
        returnValue = arrayIndex;                                       \
        goto badindex;                                                  \
    }

static int __fastcall Gv_GetArrayOrStruct(int const gameVar, int const spriteNum, int const playerNum)
{
    int const gv = gameVar & (MAXGAMEVARS - 1);
    int returnValue = 0;

    if (gameVar & GV_FLAG_STRUCT)  // struct shortcut vars
    {
        int       arrayIndexVar = *insptr++;
        int       arrayIndex = Gv_GetVar(arrayIndexVar, spriteNum, playerNum);
        int const labelNum = *insptr++;
        auto const currentActorSector = [&]() {
            return (unsigned)spriteNum < MAXSPRITES ? sprite[spriteNum].sectnum : -1;
        };

        switch (gv - sysVarIDs.structs)
        {
            case STRUCT_SPRITE_INTERNAL__:
                CHECK_INDEX(MAXSPRITES);
                returnValue = VM_GetStruct(ActorLabels[labelNum].flags, (intptr_t*)((intptr_t)&sprite[arrayIndex] + ActorLabels[labelNum].offset));
                break;

            case STRUCT_ACTOR_INTERNAL__:
                CHECK_INDEX(MAXSPRITES);
                returnValue = VM_GetStruct(ActorLabels[labelNum].flags, (intptr_t*)((intptr_t)&actor[arrayIndex] + ActorLabels[labelNum].offset));
                break;

                // no THISACTOR check here because we convert those cases to setvarvar
            case STRUCT_ACTORVAR: returnValue = Gv_GetVar(labelNum, arrayIndex, vm.playerNum); break;

                // [JM] "playervar" still needs a check. The quick-access isn't converted to setvarvar,
                //      and sprites need to be able to get vars from the closest player via vm.playerNum.
            case STRUCT_PLAYERVAR:
                if (arrayIndexVar == sysVarIDs.THISACTOR)
                    arrayIndex = vm.playerNum;
                returnValue = Gv_GetVar(labelNum, vm.spriteNum, arrayIndex);
                break;

            case STRUCT_SECTOR:
                if (arrayIndexVar == sysVarIDs.THISACTOR || arrayIndex == MAXSPRITES)
                    arrayIndex = currentActorSector();
                CHECK_INDEX(MAXSECTORS);
                returnValue = VM_GetSector(arrayIndex, labelNum);
                break;

            case STRUCT_SECTOR_INTERNAL__:
                if (arrayIndexVar == sysVarIDs.THISACTOR || arrayIndex == MAXSPRITES)
                    arrayIndex = currentActorSector();
                CHECK_INDEX(MAXSECTORS);
                returnValue = VM_GetStruct(SectorLabels[labelNum].flags, (intptr_t*)((intptr_t)&sector[arrayIndex] + SectorLabels[labelNum].offset));
                break;

            case STRUCT_WALL:
                CHECK_INDEX(MAXWALLS);
                returnValue = VM_GetWall(arrayIndex, labelNum);
                break;

            case STRUCT_WALL_INTERNAL__:
                CHECK_INDEX(MAXWALLS);
                returnValue = VM_GetStruct(WallLabels[labelNum].flags, (intptr_t*)((intptr_t)&wall[arrayIndex] + WallLabels[labelNum].offset));
                break;

            case STRUCT_SPRITE:
                CHECK_INDEX(MAXSPRITES);
                arrayIndexVar = (ActorLabels[labelNum].flags & LABEL_HASPARM2) ? Gv_GetVar(*insptr++, spriteNum, playerNum) : 0;
                returnValue = VM_GetSprite(arrayIndex, labelNum, arrayIndexVar);
                break;

            case STRUCT_SPRITEEXT_INTERNAL__:
                CHECK_INDEX(MAXSPRITES);
                returnValue = VM_GetStruct(ActorLabels[labelNum].flags, (intptr_t*)((intptr_t)&spriteext[arrayIndex] + ActorLabels[labelNum].offset));
                break;

            case STRUCT_TSPR:
                CHECK_INDEX(MAXSPRITES);
                returnValue = VM_GetStruct(TsprLabels[labelNum].flags, (intptr_t*)((intptr_t)(spriteext[arrayIndex].tspr) + TsprLabels[labelNum].offset));
                break;

            case STRUCT_PLAYER:
                if (arrayIndexVar == sysVarIDs.THISACTOR)
                    arrayIndex = vm.playerNum;
                CHECK_INDEX(MAXPLAYERS);
                arrayIndexVar = (EDUKE32_PREDICT_FALSE(PlayerLabels[labelNum].flags & LABEL_HASPARM2)) ? Gv_GetVar(*insptr++, spriteNum, playerNum) : 0;
                returnValue = VM_GetPlayer(arrayIndex, labelNum, arrayIndexVar);
                break;

            case STRUCT_PLAYER_INTERNAL__:
                if (arrayIndexVar == sysVarIDs.THISACTOR)
                    arrayIndex = vm.playerNum;
                CHECK_INDEX(MAXPLAYERS);
                returnValue = VM_GetStruct(PlayerLabels[labelNum].flags, (intptr_t*)((intptr_t)&g_player[arrayIndex].ps[0] + PlayerLabels[labelNum].offset));
                break;

            case STRUCT_THISPROJECTILE:
                CHECK_INDEX(MAXSPRITES);
                returnValue = VM_GetActiveProjectile(arrayIndex, labelNum);
                break;

            case STRUCT_PROJECTILE:
                CHECK_INDEX(MAXTILES);
                returnValue = VM_GetProjectile(arrayIndex, labelNum);
                break;

            case STRUCT_TILEDATA:
                if (arrayIndexVar == sysVarIDs.THISACTOR)
                    arrayIndex = vm.pSprite->picnum;
                CHECK_INDEX(MAXTILES);
                returnValue = VM_GetTileData(arrayIndex, labelNum);
                break;
            case STRUCT_PALDATA:
                if (arrayIndexVar == sysVarIDs.THISACTOR)
                    arrayIndex = vm.pSprite->pal;
                CHECK_INDEX(MAXPALOOKUPS);
                returnValue = VM_GetPalData(arrayIndex, labelNum);
                break;

            case STRUCT_INPUT:
                if (arrayIndexVar == sysVarIDs.THISACTOR)
                    arrayIndex = vm.playerNum;
                CHECK_INDEX(MAXPLAYERS);
                returnValue = VM_GetPlayerInput(arrayIndex, labelNum);
                break;

            case STRUCT_USERDEF:
                arrayIndexVar = (EDUKE32_PREDICT_FALSE(UserdefsLabels[labelNum].flags & LABEL_HASPARM2)) ? Gv_GetVarX(*insptr++) : 0;
                returnValue = VM_GetUserdef(labelNum, arrayIndexVar);
                break;
        }
    }
    else // if (gameVar & GV_FLAG_ARRAY)
    {
        int const arrayIndex = Gv_NormalizeArrayIndex(gv, Gv_GetVar(*insptr++, spriteNum, playerNum));

        CHECK_INDEX(Gv_ArrayScriptSize(gv));

        returnValue = Gv_GetArrayValue(gv, (aGameArrays[gv].flags & GAMEARRAY_EACHPLAYER)
                                           ? arrayIndex + Gv_ArrayScriptSize(gv) * Gv_ArrayPlayerBlock(playerNum) : arrayIndex);
    }

    return returnValue;

badindex:
    LOG_F(ERROR, "%s:%d: Invalid index %d for '%s'", VM_FILENAME(insptr), VM_DECODE_LINE_NUMBER(g_tw), returnValue,
        (gameVar & GV_FLAG_ARRAY) ? aGameArrays[gv].szLabel : aGameVars[gv].szLabel);
    return -1;
}


// NNBuild: the values a script reads that belong to this computer alone (which
// player is "me", the clock, the screen, the camera, the weapon as drawn)
// differ between the computers of a network game. Read during the game tick
// they make each computer play the game differently: Ion Fury's scripts, written
// for one player, move effects and spawn rain with them every tick. In a
// network game, during the tick, they read as values every computer agrees on:
// "me" is the player the script is working for (the actor's nearest player, or
// the sprite's when the script chose one, or the first player), the clock is
// the game's own clock (lockclock), and the screen and camera are that player's
// view on a 320x200 screen. Drawing and menus outside the tick are unchanged,
// and so is a game for one player.
// Whether the script now running is the game's logic, which every computer of a
// network game runs alike, rather than drawing, menus, sound or the like, which
// each computer runs for itself. Actor code runs only in the game tick; events
// by their kind. EVENT_FAKEDOMOVETHINGS is the prediction of one's own moves.
bool VM_EventIsLocal(int const event)
{
    static int8_t local[MAXEVENTS];
    static bool init;
    if (!init)
    {
        init = true;
        static char const *const parts[] = { "DISPLAY", "MENU", "SCREEN", "LOADTILE", "MENUTILE", "BONUSTILE", "LOGO", "ANIMATESPRITES",
                                             "SOUND", "CUTSCENE", "DRAWWEAPON", "CAPIR", "MUSICSLOT", "INIT", "SETDEFAULTS",
                                             "VALIDATESTART", "NEWGAMECUSTOM", "LOADGAME", "SAVEGAME", "FAKEDOMOVETHINGS", "CHANGEMENU" };
        for (int e = 0; e < MAXEVENTS; e++)
            for (char const *part : parts)
                if (strstr(EventNames[e], part) && strcmp(EventNames[e], "EVENT_RECOGSOUND"))
                    local[e] = 1;
    }
    return (unsigned)event < MAXEVENTS && local[event];
}

int g_nnbLocalDepth; // >0 while packets are read (Net_ParsePackets): sounds then are this computer's (sounds.cpp)

bool VM_InGameLogic(void)
{
    extern int g_nnbSimDepth;
    if (g_currentEvent >= 0)
        return !VM_EventIsLocal(g_currentEvent);
    return g_nnbSimDepth > 0;
}

int Gv_SimPlayer(void)
{
    // EVENT_WORLD can run in the dedicated host's slot. It has a network
    // connection but no actor. Fury's particle scripts use myconnectindex
    // as a viewer and measure distance to that player's sprite.
    if ((unsigned)vm.playerNum < MAXPLAYERS && g_player[vm.playerNum].ps && g_player[vm.playerNum].connected
        && !(g_netServerDedicated && vm.playerNum == connecthead))
        return vm.playerNum;
    if ((unsigned)vm.spriteNum < MAXSPRITES && sprite[vm.spriteNum].statnum != MAXSTATUS)
    {
        int const p = A_FindPlayer(&sprite[vm.spriteNum], NULL);
        if ((unsigned)p < MAXPLAYERS && g_player[p].ps)
            return p;
    }
    int const first = G_GetFirstPlayingPlayer();
    return first >= 0 ? first : connecthead;
}

// weaponcount in a network game's logic: one per player. In single player
// it is the global the weapon drawing sets to kickback_pic every frame, which
// the scripts then change (Ion Fury's chaingun counts its spin with it); here
// each tick starts it at the player's kickback_pic (G_DoMoveThings).
int g_simKb[MAXPLAYERS];

int Gv_SimValue(gamevar_t const &var, int const value)
{
    if (!NNB_SharedRules())
        return value;

    void const *const a = (void const *)var.lValue;
    int const p = Gv_SimPlayer();
    auto const ps = g_player[p].ps;
    if (!ps)
        return value;

    if (a == &myconnectindex || a == &screenpeek) return p;
    if (a == &totalclock) return (int)lockclock;
    if (a == &g_currentweapon) return ps->curr_weapon;
    if (a == &g_kb) return g_simKb[p];
    if (a == &xdim) return 320;
    if (a == &ydim) return 200;
    if (a == &windowxy1.x || a == &windowxy1.y) return 0;
    if (a == &windowxy2.x) return 319;
    if (a == &windowxy2.y) return 199;
    if (a == &viewingrange || a == &yxaspect) return 65536;
    if (a == &g_currentFrameRate) return REALGAMETICSPERSEC;
#ifdef USE_OPENGL
    // The renderer: a server, a web page and a computer set to classic draw
    // in software (0), the others with OpenGL. Ion Fury's ladder sets the
    // player's view pitch, which aims the weapon, by it.
    if (a == &rendmode) return 0;
#endif
    if (a == &g_gs || a == &g_looking_arc || a == &g_gun_pos || a == &g_weapon_xoffset || a == &g_looking_angSR1
        || a == &display_mirror || a == &g_cameraDistance || a == &g_cameraClock)
        return 0;

    bool const q16 = (var.flags & GAMEVAR_PTR_MASK) == GAMEVAR_Q16PTR;
    auto angle = [q16](fix16_t v) { return q16 ? fix16_to_int(v) : (int)v; };
    if (a == &ud.camerapos.x || a == &predictedPlayer.pos.x) return ps->pos.x;
    if (a == &ud.camerapos.y || a == &predictedPlayer.pos.y) return ps->pos.y;
    if (a == &ud.camerapos.z || a == &predictedPlayer.pos.z) return ps->pos.z;
    if (a == &ud.cameraq16ang || a == &predictedPlayer.q16ang) return angle(ps->q16ang);
    if (a == &ud.cameraq16horiz || a == &predictedPlayer.q16horiz) return angle(ps->q16horiz);
    if (a == &ud.camerasect || a == &predictedPlayer.cursectnum) return ps->cursectnum;
    if (a == &predictedPlayer.opos.x) return ps->opos.x;
    if (a == &predictedPlayer.opos.y) return ps->opos.y;
    if (a == &predictedPlayer.opos.z) return ps->opos.z;
    if (a == &predictedPlayer.vel.x) return ps->vel.x;
    if (a == &predictedPlayer.vel.y) return ps->vel.y;
    if (a == &predictedPlayer.vel.z) return ps->vel.z;
    if (a == &predictedPlayer.q16horizoff) return angle(ps->q16horizoff);
    if (a == &predictedPlayer.oq16horiz) return angle(ps->oq16horiz);
    if (a == &predictedPlayer.oq16horizoff) return angle(ps->oq16horizoff);
    if (a == &predictedPlayer.oq16ang) return angle(ps->oq16ang);
    if (a == &predictedPlayer.jumping_counter) return ps->jumping_counter;
    if (a == &predictedPlayer.jumping_toggle) return ps->jumping_toggle;
    if (a == &predictedPlayer.on_ground) return ps->on_ground;
    if (a == &predictedPlayer.hard_landing) return ps->hard_landing;
    if (a == &predictedPlayer.return_to_center) return ps->return_to_center;
    return value;
}

int __fastcall Gv_GetVar(int id, int iActor, int iPlayer)
{
    if (id & (GV_FLAG_STRUCT | GV_FLAG_ARRAY))
        return Gv_GetArrayOrStruct(id, iActor, iPlayer);
    if (id == sysVarIDs.THISACTOR)
        return iActor;
    if (id == GV_FLAG_CONSTANT)
        return *insptr++;

    auto const& var = aGameVars[id & (MAXGAMEVARS - 1)];

    // Only the read-only system variables can alias multiplayer settings.
    // Skip these lookups on every read of a script's own variables.
    if (EDUKE32_PREDICT_FALSE((var.flags & (GAMEVAR_SYSTEM | GAMEVAR_READONLY)) == (GAMEVAR_SYSTEM | GAMEVAR_READONLY)))
    {
        if (id == sysVarIDs.RESPAWN_MONSTERS)   return DMFLAGS_TEST(DMFLAG_RESPAWNMONSTERS);
        if (id == sysVarIDs.RESPAWN_ITEMS)      return DMFLAGS_TEST(DMFLAG_RESPAWNITEMS);
        if (id == sysVarIDs.RESPAWN_INVENTORY)  return DMFLAGS_TEST(DMFLAG_RESPAWNINVENTORY);
        if (id == sysVarIDs.MONSTERS_OFF)       return DMFLAGS_TEST(DMFLAG_NOMONSTERS);
        if (id == sysVarIDs.MARKER)             return DMFLAGS_TEST(DMFLAG_MARKERS);
        if (id == sysVarIDs.FFIRE)              return DMFLAGS_TEST(DMFLAG_FRIENDLYFIRE);
    }

    int returnValue = 0;

    switch (var.flags & (GAMEVAR_USER_MASK | GAMEVAR_PTR_MASK))
    {
        default:                returnValue = var.lValue; break;
        case GAMEVAR_PERACTOR:  returnValue = var.pValues[iActor & (MAXSPRITES - 1)]; break;
        case GAMEVAR_PERPLAYER: returnValue = var.pValues[Gv_PlayerSlot(var, iPlayer)]; break;
        case GAMEVAR_RAWQ16PTR:
        case GAMEVAR_INT32PTR:  returnValue = *(int32_t*)var.lValue; break;
        case GAMEVAR_INT16PTR:  returnValue = *(int16_t*)var.lValue; break;
        case GAMEVAR_INT8PTR:   returnValue = *(uint8_t*)var.lValue; break;
        case GAMEVAR_Q16PTR:    returnValue = fix16_to_int(*(fix16_t*)var.lValue); break;
    }

    if (EDUKE32_PREDICT_FALSE(var.flags & GAMEVAR_SYNCCHECK))
    {
        if (VM_InGameLogic())
        {
            returnValue = Gv_SimValue(var, returnValue);
            static int logIt = -1;
            if (logIt < 0) logIt = getenv("NNB_SIMVARLOG") != nullptr;
            if (logIt)
            {
                static std::set<uint64_t> seen;
                uint64_t const key = ((uint64_t)(id & (MAXGAMEVARS - 1)) << 40) | ((uint64_t)(g_currentEvent & 0xffff) << 20) | (uint64_t)(vm.pSprite ? vm.pSprite->picnum & 0xfffff : 0);
                if (seen.insert(key).second)
                    LOG_F(INFO, "simvar: %s read in the game tick (event %d, actor tile %d)", var.szLabel, g_currentEvent, vm.pSprite ? vm.pSprite->picnum : -1);
            }
        }
    }

    return NEGATE_ON_CONDITION(returnValue, id & GV_FLAG_NEGATIVE);
}

bool Gv_SimPointerVar(gamevar_t const &var)
{
    return var.lValue == (intptr_t)&g_kb && NNB_SharedRules() && VM_InGameLogic();
}

static FORCE_INLINE void __fastcall setvar__(int const gameVar, int const newValue, int const spriteNum, int const playerNum)
{
    gamevar_t& var = aGameVars[gameVar];
    switch (var.flags & (GAMEVAR_USER_MASK | GAMEVAR_PTR_MASK))
    {
        default:                var.lValue = newValue; break;
        case GAMEVAR_PERPLAYER:
        {
            bool const everyone = Gv_ForEveryPlayer(var, playerNum);
            if (everyone)
                for (int p = 0; p < MAXPLAYERS; p++)
                    var.pValues[p] = newValue;
            else
                var.pValues[playerNum & (MAXPLAYERS - 1)] = newValue;
            if (gameVar == g_furyRecoilVar && (everyone || playerNum == myconnectindex))
                Net_FuryRecoilWritten();
            break;
        }
        case GAMEVAR_PERACTOR:  GV_ACTOR_WRITE(gameVar, spriteNum); var.pValues[spriteNum & (MAXSPRITES - 1)] = newValue; break;
        case GAMEVAR_RAWQ16PTR:
        case GAMEVAR_INT32PTR:
            // NNBuild: in a network game's logic weaponcount is its player's
            // own (g_simKb, read by Gv_SimValue); writing the global instead
            // left Ion Fury's chaingun unable to spin up with alt fire from rest
            // ("add weaponcount 1" then "setp[].kickback_pic weaponcount").
            if (Gv_SimPointerVar(var))
            {
                g_simKb[Gv_SimPlayer() & (MAXPLAYERS - 1)] = newValue;
                break;
            }
            *((int32_t*)var.lValue) = (int32_t)newValue;
            break;
        case GAMEVAR_INT16PTR:  *((int16_t*)var.lValue) = (int16_t)newValue; break;
        case GAMEVAR_INT8PTR:   *((uint8_t*)var.lValue) = (uint8_t)newValue; break;
        case GAMEVAR_Q16PTR:    *(fix16_t*)var.lValue = fix16_from_int((int16_t)newValue); break;
    }
}

void __fastcall Gv_SetVar(int id, int lValue, int iActor, int iPlayer)
{
    if (!(id & (GV_FLAG_CONSTANT | GV_FLAG_ARRAY | GV_FLAG_STRUCT)) && (id < 0 || id >= g_gameVarCount))
    {
        OSD_Printf(CON_ERROR "Gv_SetVar(): tried to set invalid gamevar ID (%d) from sprite %d (%d), player %d\n",g_errorLineNum,VM_GetKeywordForID(g_tw),id,vm.spriteNum,TrackerCast(sprite[vm.spriteNum].picnum),vm.playerNum);
        return;
    }
    //Bsprintf(g_szBuf,"SGVI: %d ('%s') to %d for %d %d",id,aGameVars[id].szLabel,lValue,iActor,iPlayer);
    //AddLog(g_szBuf);

    switch (aGameVars[id].flags & (GAMEVAR_USER_MASK|GAMEVAR_PTR_MASK))
    {
    case GAMEVAR_PERPLAYER:
        if ((iPlayer < 0 || iPlayer > MAXPLAYERS-1) && !(aGameVars[id].flags & GAMEVAR_EACHPLAYER))
        {
            OSD_Printf(CON_ERROR "Gv_SetVar(): invalid player (%d) for per-player gamevar %s from sprite %d, player %d\n",g_errorLineNum,VM_GetKeywordForID(g_tw),iPlayer,aGameVars[id].szLabel,vm.spriteNum,vm.playerNum);
            return;
        }
        break;
    case GAMEVAR_PERACTOR:
        if (iActor < 0 || iActor > MAXSPRITES-1)
        {
            OSD_Printf(CON_ERROR "Gv_SetVar(): invalid sprite (%d) for per-actor gamevar %s from sprite %d (%d), player %d\n",g_errorLineNum,VM_GetKeywordForID(g_tw),iActor,aGameVars[id].szLabel,vm.spriteNum,TrackerCast(sprite[vm.spriteNum].picnum),vm.playerNum);
            return;
        }
        break;
    }

    setvar__(id, lValue, iActor, iPlayer);
}


int __fastcall Gv_GetVarX(int id)
{
    return Gv_GetVar(id, vm.spriteNum, vm.playerNum);
}

void __fastcall Gv_SetVarX(int id, int lValue)
{
    setvar__(id, lValue, vm.spriteNum, vm.playerNum);
}

int Gv_GetVarByLabel(const char *szGameLabel, int lDefault, int iActor, int iPlayer)
{
    int gameVar = hash_find(&h_gamevars,szGameLabel);
    return EDUKE32_PREDICT_TRUE(gameVar >= 0) ? Gv_GetVar(gameVar, iActor, iPlayer) : lDefault;
}

int Gv_SetVarByLabel(const char *szGameLabel, int lValue, int iActor, int iPlayer)
{
    int const gameVar = hash_find(&h_gamevars, szGameLabel);

    if (EDUKE32_PREDICT_FALSE(gameVar < 0))
        return 0;

    Gv_SetVar(gameVar, lValue, iActor, iPlayer);
    return 1;
}

static intptr_t* Gv_GetVarDataPtr(const char* szGameLabel)
{
    int const gameVar = hash_find(&h_gamevars, szGameLabel);

    if (EDUKE32_PREDICT_FALSE((unsigned)gameVar >= MAXGAMEVARS))
        return NULL;

    gamevar_t& var = aGameVars[gameVar];

    if (var.flags & (GAMEVAR_USER_MASK | GAMEVAR_PTR_MASK))
        return var.pValues;

    return &(var.lValue);
}

// Will set members that were overridden at CON translation time to 1.
// For example, if
//   gamevar WEAPON1_SHOOTS 2200 GAMEVAR_PERPLAYER
// was specified at file scope, g_weaponOverridden[1].Shoots will be 1.
//weapondata_t g_weaponOverridden[MAX_WEAPONS]; // Seemingly unused?

static weapondata_t weapondefaults[MAX_WEAPONS] = {
    /*
        WorksLike, Clip, Reload, FireDelay, TotalTime, HoldDelay,
        Flags,
        Shoots, SpawnTime, Spawn, ShotsPerBurst, InitialSound, FireSound, Sound2Time, Sound2Sound,
        ReloadSound1, ReloadSound2, SelectSound, FlashColor
    */
#ifndef EDUKE32_STANDALONE
    {
        KNEE_WEAPON, 0, 0, 7, 14, 0,
        WEAPON_NOVISIBLE | WEAPON_RANDOMRESTART | WEAPON_AUTOMATIC,
        KNEE__, 0, 0, 0, 0, 0, 0,
        0, EJECT_CLIP, INSERT_CLIP, 0, 0
    },

    {
        PISTOL_WEAPON, 12, 27, 2, 5, 0,
        WEAPON_RELOAD_TIMING,
        SHOTSPARK1__, 2, SHELL__, 0, 0, PISTOL_FIRE, 0, 0,
        EJECT_CLIP, INSERT_CLIP, INSERT_CLIP, RGB_TO_INT(255, 95, 0)
    },

    {
        SHOTGUN_WEAPON, 0, 13, 4, 30, 0,
        WEAPON_CHECKATRELOAD,
        SHOTGUN__, 24, SHOTGUNSHELL__, 7, 0, SHOTGUN_FIRE, 15, SHOTGUN_COCK,
        EJECT_CLIP, INSERT_CLIP, SHOTGUN_COCK, RGB_TO_INT(255, 95, 0)
    },

    {
        CHAINGUN_WEAPON, 0, 0, 3, 12, 3,
        WEAPON_AUTOMATIC | WEAPON_FIREEVERYTHIRD | WEAPON_AMMOPERSHOT | WEAPON_SPAWNTYPE3 | WEAPON_RESET,
        CHAINGUN__, 1, SHELL__, 0, 0, CHAINGUN_FIRE, 0, 0,
        EJECT_CLIP, INSERT_CLIP, SELECT_WEAPON, RGB_TO_INT(255, 95, 0)
    },

    {
        RPG_WEAPON, 0, 0, 4, 20, 0,
        0,
        RPG__, 0, 0, 0, 0, 0, 0, 0,
        EJECT_CLIP, INSERT_CLIP, SELECT_WEAPON, RGB_TO_INT(255, 95, 0)
    },

    {
        HANDBOMB_WEAPON, 0, 30, 6, 19, 12,
        WEAPON_THROWIT,
        HEAVYHBOMB__, 0, 0, 0, 0, 0, 0,
        0, EJECT_CLIP, INSERT_CLIP, 0, 0
    },

    {
        SHRINKER_WEAPON, 0, 0, 10, 12, 0,
        WEAPON_GLOWS,
        SHRINKER__, 0, 0, 0, SHRINKER_FIRE, 0, 0, 0,
        EJECT_CLIP, INSERT_CLIP, SELECT_WEAPON, RGB_TO_INT(176, 252, 120)
    },

    {
        DEVISTATOR_WEAPON, 0, 0, 3, 6, 5,
        WEAPON_FIREEVERYOTHER | WEAPON_AMMOPERSHOT,
        RPG__, 0, 0, 2, CAT_FIRE, 0, 0, 0,
        EJECT_CLIP, INSERT_CLIP, SELECT_WEAPON, RGB_TO_INT(255, 95, 0)
    },

    {
        TRIPBOMB_WEAPON, 0, 16, 3, 16, 7,
        WEAPON_NOVISIBLE | WEAPON_STANDSTILL | WEAPON_CHECKATRELOAD,
        HANDHOLDINGLASER__, 0, 0, 0, 0, 0, 0,
        0, EJECT_CLIP, INSERT_CLIP, 0, 0
    },

    {
        FREEZE_WEAPON, 0, 0, 3, 5, 0,
        WEAPON_RESET,
        FREEZEBLAST__, 0, 0, 0, CAT_FIRE, CAT_FIRE, 0, 0,
        EJECT_CLIP, INSERT_CLIP, SELECT_WEAPON, RGB_TO_INT(72, 88, 140)
    },

    {
        HANDREMOTE_WEAPON, 0, 10, 2, 10, 0,
        WEAPON_BOMB_TRIGGER | WEAPON_NOVISIBLE,
        0, 0, 0, 0, 0, 0, 0,
        0, EJECT_CLIP, INSERT_CLIP, 0, 0
    },

    {
        GROW_WEAPON, 0, 0, 3, 5, 0,
        WEAPON_GLOWS,
        GROWSPARK__, 0, 0, 0, 0, EXPANDERSHOOT, 0, 0,
        EJECT_CLIP, INSERT_CLIP, SELECT_WEAPON, RGB_TO_INT(216, 52, 20)
    },

    {
        FLAMETHROWER_WEAPON, 0, 0, 2, 16, 0,
        WEAPON_RESET,
        FIREBALL__, 0, 0, 0, FLAMETHROWER_INTRO, FLAMETHROWER_INTRO, 0, 0,
        EJECT_CLIP, INSERT_CLIP, SELECT_WEAPON, RGB_TO_INT(216, 52, 20)
    },

#endif
};

#define ADDWEAPONVAR(Weapidx, Membname) do { \
    Bsprintf(aszBuf, "WEAPON%d_" #Membname, Weapidx); \
    Bstrupr(aszBuf); \
    Gv_NewVar(aszBuf, weapondefaults[Weapidx].Membname, GAMEVAR_PERPLAYER | GAMEVAR_SYSTEM); \
} while (0)

void Gv_ResetSystemDefaults(void)
{
    // call many times...

    int i,j;
    char aszBuf[64];

    //AddLog("ResetWeaponDefaults");

    for (j=MAXPLAYERS-1;j>=0;j--)
    {
        for (i=MAX_WEAPONS-1;i>=0;i--)
        {
            Bsprintf(aszBuf,"WEAPON%d_CLIP",i);
            aplWeaponClip[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf,"WEAPON%d_RELOAD",i);
            aplWeaponReload[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf,"WEAPON%d_FIREDELAY",i);
            aplWeaponFireDelay[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf,"WEAPON%d_TOTALTIME",i);
            aplWeaponTotalTime[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf,"WEAPON%d_HOLDDELAY",i);
            aplWeaponHoldDelay[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf,"WEAPON%d_FLAGS",i);
            aplWeaponFlags[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf,"WEAPON%d_SHOOTS",i);
            aplWeaponShoots[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf,"WEAPON%d_SPAWNTIME",i);
            aplWeaponSpawnTime[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf,"WEAPON%d_SPAWN",i);
            aplWeaponSpawn[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf,"WEAPON%d_SHOTSPERBURST",i);
            aplWeaponShotsPerBurst[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf,"WEAPON%d_WORKSLIKE",i);
            aplWeaponWorksLike[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf,"WEAPON%d_INITIALSOUND",i);
            aplWeaponInitialSound[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf,"WEAPON%d_FIRESOUND",i);
            aplWeaponFireSound[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf,"WEAPON%d_SOUND2TIME",i);
            aplWeaponSound2Time[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf,"WEAPON%d_SOUND2SOUND",i);
            aplWeaponSound2Sound[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf,"WEAPON%d_RELOADSOUND1",i);
            aplWeaponReloadSound1[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf,"WEAPON%d_RELOADSOUND2",i);
            aplWeaponReloadSound2[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf,"WEAPON%d_SELECTSOUND",i);
            aplWeaponSelectSound[i][j]=Gv_GetVarByLabel(aszBuf,0, -1, j);
            Bsprintf(aszBuf, "WEAPON%d_FLASHCOLOR", i);
            aplWeaponFlashColor[i][j] = Gv_GetVarByLabel(aszBuf, 0, -1, j);
        }
    }

    sysVarIDs.RETURN = Gv_GetVarIndex("RETURN");
    sysVarIDs.WEAPON = Gv_GetVarIndex("WEAPON");
    sysVarIDs.WORKSLIKE = Gv_GetVarIndex("WORKSLIKE");
    sysVarIDs.ZRANGE = Gv_GetVarIndex("ZRANGE");
    sysVarIDs.ANGRANGE = Gv_GetVarIndex("ANGRANGE");
    sysVarIDs.AUTOAIMANGLE = Gv_GetVarIndex("AUTOAIMANGLE");
    sysVarIDs.LOTAG = Gv_GetVarIndex("LOTAG");
    sysVarIDs.HITAG = Gv_GetVarIndex("HITAG");
    sysVarIDs.TEXTURE = Gv_GetVarIndex("TEXTURE");
    sysVarIDs.THISACTOR = Gv_GetVarIndex("THISACTOR");

    sysVarIDs.RESPAWN_MONSTERS = Gv_GetVarIndex("RESPAWN_MONSTERS");
    sysVarIDs.RESPAWN_ITEMS = Gv_GetVarIndex("RESPAWN_ITEMS");
    sysVarIDs.RESPAWN_INVENTORY = Gv_GetVarIndex("RESPAWN_INVENTORY");
    sysVarIDs.MONSTERS_OFF = Gv_GetVarIndex("MONSTERS_OFF");
    sysVarIDs.MARKER = Gv_GetVarIndex("MARKER");
    sysVarIDs.FFIRE = Gv_GetVarIndex("FFIRE");

    sysVarIDs.structs = Gv_GetVarIndex("sprite");

    for (auto& tile : g_tile)
        if (tile.defproj)
            *tile.proj = *tile.defproj;

    //AddLog("EOF:ResetWeaponDefaults");
}

static void Gv_AddSystemVars(void)
{
    // only call ONCE
    char aszBuf[64];

    //AddLog("Gv_AddSystemVars");

    // special vars for struct access
    // KEEPINSYNC gamedef.h: enum QuickStructureAccess_t (including order)
    Gv_NewVar("sprite",         -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("__sprite__",     -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("__actor__",      -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("__spriteext__",  -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("sector",         -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("__sector__",     -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("wall",           -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("__wall__",       -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("player",         -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("__player__",     -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("actorvar",       -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("playervar",      -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("tspr",           -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("projectile",     -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("thisprojectile", -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("userdef",        -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("input",          -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("tiledata",       -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);
    Gv_NewVar("paldata",        -1, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_SPECIAL);

    if (NAM_WW2GI)
    {
        weapondefaults[PISTOL_WEAPON].Clip = 20;
        weapondefaults[PISTOL_WEAPON].Reload = 50;
        weapondefaults[PISTOL_WEAPON].Flags |= WEAPON_HOLSTER_CLEARS_CLIP;

        weapondefaults[SHRINKER_WEAPON].TotalTime = 30;

        weapondefaults[GROW_WEAPON].TotalTime = 30;

        if (WW2GI)
        {
            weapondefaults[KNEE_WEAPON].HoldDelay = 14;
            weapondefaults[KNEE_WEAPON].Reload = 30;

            weapondefaults[PISTOL_WEAPON].Flags |= WEAPON_AUTOMATIC;

            weapondefaults[SHOTGUN_WEAPON].TotalTime = 31;

            weapondefaults[CHAINGUN_WEAPON].FireDelay = 1;
            weapondefaults[CHAINGUN_WEAPON].HoldDelay = 10;
            weapondefaults[CHAINGUN_WEAPON].Reload = 30;
            weapondefaults[CHAINGUN_WEAPON].SpawnTime = 0;

            weapondefaults[RPG_WEAPON].Reload = 30;

            weapondefaults[DEVISTATOR_WEAPON].FireDelay = 2;
            weapondefaults[DEVISTATOR_WEAPON].Flags = WEAPON_FIREEVERYOTHER;
            weapondefaults[DEVISTATOR_WEAPON].Reload = 30;
            weapondefaults[DEVISTATOR_WEAPON].ShotsPerBurst = 0;
            weapondefaults[DEVISTATOR_WEAPON].TotalTime = 5;

            weapondefaults[TRIPBOMB_WEAPON].Flags = WEAPON_STANDSTILL;
            weapondefaults[TRIPBOMB_WEAPON].HoldDelay = 0;
            weapondefaults[TRIPBOMB_WEAPON].Reload = 30;

            weapondefaults[FREEZE_WEAPON].Flags = WEAPON_FIREEVERYOTHER;

            weapondefaults[HANDREMOTE_WEAPON].Reload = 30;

            weapondefaults[GROW_WEAPON].InitialSound = EXPANDERSHOOT;
        }
    }

    for (int i = 0; i < MAX_WEAPONS; i++)
    {
        ADDWEAPONVAR(i, Clip);
        ADDWEAPONVAR(i, FireDelay);
        ADDWEAPONVAR(i, FireSound);
        ADDWEAPONVAR(i, Flags);
        ADDWEAPONVAR(i, FlashColor);
        ADDWEAPONVAR(i, HoldDelay);
        ADDWEAPONVAR(i, InitialSound);
        ADDWEAPONVAR(i, Reload);
        ADDWEAPONVAR(i, ReloadSound1);
        ADDWEAPONVAR(i, ReloadSound2);
        ADDWEAPONVAR(i, SelectSound);
        ADDWEAPONVAR(i, Shoots);
        ADDWEAPONVAR(i, ShotsPerBurst);
        ADDWEAPONVAR(i, Sound2Sound);
        ADDWEAPONVAR(i, Sound2Time);
        ADDWEAPONVAR(i, Spawn);
        ADDWEAPONVAR(i, SpawnTime);
        ADDWEAPONVAR(i, TotalTime);
        ADDWEAPONVAR(i, WorksLike);
    }

    Gv_NewVar("GRENADE_LIFETIME", NAM_GRENADE_LIFETIME, GAMEVAR_PERPLAYER | GAMEVAR_SYSTEM);
    Gv_NewVar("GRENADE_LIFETIME_VAR", NAM_GRENADE_LIFETIME_VAR, GAMEVAR_PERPLAYER | GAMEVAR_SYSTEM);

    Gv_NewVar("STICKYBOMB_LIFETIME", NAM_GRENADE_LIFETIME, GAMEVAR_PERPLAYER | GAMEVAR_SYSTEM);
    Gv_NewVar("STICKYBOMB_LIFETIME_VAR", NAM_GRENADE_LIFETIME_VAR, GAMEVAR_PERPLAYER | GAMEVAR_SYSTEM);

    Gv_NewVar("TRIPBOMB_CONTROL", TRIPBOMB_TRIPWIRE, GAMEVAR_PERPLAYER | GAMEVAR_SYSTEM);
    Gv_NewVar("PIPEBOMB_CONTROL", NAM_WW2GI?PIPEBOMB_TIMER:PIPEBOMB_REMOTE, GAMEVAR_PERPLAYER | GAMEVAR_SYSTEM);

    Gv_NewVar("DMFLAGS", (intptr_t)&ud.dmflags, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR);
    Gv_NewVar("RESPAWN_MONSTERS", 0, GAMEVAR_SYSTEM | GAMEVAR_READONLY);
    Gv_NewVar("RESPAWN_ITEMS", 0, GAMEVAR_SYSTEM | GAMEVAR_READONLY);
    Gv_NewVar("RESPAWN_INVENTORY", 0, GAMEVAR_SYSTEM | GAMEVAR_READONLY);
    Gv_NewVar("MONSTERS_OFF", 0, GAMEVAR_SYSTEM | GAMEVAR_READONLY);
    Gv_NewVar("MARKER", 0, GAMEVAR_SYSTEM | GAMEVAR_READONLY);
    Gv_NewVar("FFIRE", 0, GAMEVAR_SYSTEM | GAMEVAR_READONLY);

    Gv_NewVar("LEVEL",(intptr_t)&ud.level_number, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_READONLY);
    Gv_NewVar("VOLUME",(intptr_t)&ud.volume_number, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_READONLY);

    Gv_NewVar("COOP",(intptr_t)&ud.coop, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR);
    Gv_NewVar("MULTIMODE",(intptr_t)&ud.multimode, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR);

    Gv_NewVar("WEAPON", 0, GAMEVAR_PERPLAYER | GAMEVAR_READONLY | GAMEVAR_SYSTEM);
    Gv_NewVar("WORKSLIKE", 0, GAMEVAR_PERPLAYER | GAMEVAR_READONLY | GAMEVAR_SYSTEM);
    Gv_NewVar("RETURN", 0, GAMEVAR_SYSTEM);
    Gv_NewVar("ZRANGE", 4, GAMEVAR_PERPLAYER | GAMEVAR_SYSTEM);
    Gv_NewVar("ANGRANGE", 18, GAMEVAR_PERPLAYER | GAMEVAR_SYSTEM);
    Gv_NewVar("AUTOAIMANGLE", 0, GAMEVAR_PERPLAYER | GAMEVAR_SYSTEM);
    Gv_NewVar("LOTAG", 0, GAMEVAR_SYSTEM);
    Gv_NewVar("HITAG", 0, GAMEVAR_SYSTEM);
    Gv_NewVar("TEXTURE", 0, GAMEVAR_SYSTEM);
    Gv_NewVar("THISACTOR", 0, GAMEVAR_READONLY | GAMEVAR_SYSTEM);
    Gv_NewVar("myconnectindex", (intptr_t)&myconnectindex, GAMEVAR_READONLY | GAMEVAR_INT32PTR | GAMEVAR_SYSTEM | GAMEVAR_SYNCCHECK);
    Gv_NewVar("screenpeek", (intptr_t)&screenpeek, GAMEVAR_READONLY | GAMEVAR_INT32PTR | GAMEVAR_SYSTEM | GAMEVAR_SYNCCHECK);
    Gv_NewVar("currentweapon",(intptr_t)&g_currentweapon, GAMEVAR_INT32PTR | GAMEVAR_SYSTEM | GAMEVAR_SYNCCHECK);
    Gv_NewVar("gs",(intptr_t)&g_gs, GAMEVAR_INT32PTR | GAMEVAR_SYSTEM | GAMEVAR_SYNCCHECK);
    Gv_NewVar("looking_arc",(intptr_t)&g_looking_arc, GAMEVAR_INT32PTR | GAMEVAR_SYSTEM | GAMEVAR_SYNCCHECK);
    Gv_NewVar("gun_pos",(intptr_t)&g_gun_pos, GAMEVAR_INT32PTR | GAMEVAR_SYSTEM | GAMEVAR_SYNCCHECK);
    Gv_NewVar("weapon_xoffset",(intptr_t)&g_weapon_xoffset, GAMEVAR_INT32PTR | GAMEVAR_SYSTEM | GAMEVAR_SYNCCHECK);
    Gv_NewVar("weaponcount",(intptr_t)&g_kb, GAMEVAR_INT32PTR | GAMEVAR_SYSTEM | GAMEVAR_SYNCCHECK);
    Gv_NewVar("looking_angSR1",(intptr_t)&g_looking_angSR1, GAMEVAR_INT32PTR | GAMEVAR_SYSTEM | GAMEVAR_SYNCCHECK);
    Gv_NewVar("xdim",(intptr_t)&xdim, GAMEVAR_INT32PTR | GAMEVAR_SYSTEM | GAMEVAR_READONLY | GAMEVAR_SYNCCHECK);
    Gv_NewVar("ydim",(intptr_t)&ydim, GAMEVAR_INT32PTR | GAMEVAR_SYSTEM | GAMEVAR_READONLY | GAMEVAR_SYNCCHECK);
    Gv_NewVar("windowx1",(intptr_t)&windowxy1.x, GAMEVAR_INT32PTR | GAMEVAR_SYSTEM | GAMEVAR_READONLY | GAMEVAR_SYNCCHECK);
    Gv_NewVar("windowx2",(intptr_t)&windowxy2.x, GAMEVAR_INT32PTR | GAMEVAR_SYSTEM | GAMEVAR_READONLY | GAMEVAR_SYNCCHECK);
    Gv_NewVar("windowy1",(intptr_t)&windowxy1.y, GAMEVAR_INT32PTR | GAMEVAR_SYSTEM | GAMEVAR_READONLY | GAMEVAR_SYNCCHECK);
    Gv_NewVar("windowy2",(intptr_t)&windowxy2.y, GAMEVAR_INT32PTR | GAMEVAR_SYSTEM | GAMEVAR_READONLY | GAMEVAR_SYNCCHECK);
    Gv_NewVar("totalclock",(intptr_t)&totalclock, GAMEVAR_INT32PTR | GAMEVAR_SYSTEM | GAMEVAR_READONLY | GAMEVAR_SYNCCHECK);
    //Gv_NewVar("lastvisinc",(intptr_t)&lastvisinc, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("numsectors",(intptr_t)&numsectors, GAMEVAR_SYSTEM | GAMEVAR_INT16PTR | GAMEVAR_READONLY);

    Gv_NewVar("current_menu",(intptr_t)&g_currentMenu, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_READONLY);
    Gv_NewVar("numplayers",(intptr_t)&numplayers, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_READONLY);
    Gv_NewVar("automapping",(intptr_t)&automapping, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR);
    Gv_NewVar("viewingrange",(intptr_t)&viewingrange, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_READONLY | GAMEVAR_SYNCCHECK);
    Gv_NewVar("yxaspect",(intptr_t)&yxaspect, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_READONLY | GAMEVAR_SYNCCHECK);
    Gv_NewVar("gravitationalconstant",(intptr_t)&g_spriteGravity, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR);
    Gv_NewVar("gametype_flags",(intptr_t)&Gametypes[ud.coop].flags, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR);
    Gv_NewVar("framerate",(intptr_t)&g_currentFrameRate, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_READONLY | GAMEVAR_SYNCCHECK);

    Gv_NewVar("camerax",(intptr_t)&ud.camerapos.x, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("cameray",(intptr_t)&ud.camerapos.y, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("cameraz",(intptr_t)&ud.camerapos.z, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("cameraang",(intptr_t)&ud.cameraq16ang, GAMEVAR_SYSTEM | GAMEVAR_Q16PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("cameraq16ang", (intptr_t)&ud.cameraq16ang, GAMEVAR_SYSTEM | GAMEVAR_RAWQ16PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("camerahoriz",(intptr_t)&ud.cameraq16horiz, GAMEVAR_SYSTEM | GAMEVAR_Q16PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("cameraq16horiz", (intptr_t)&ud.cameraq16horiz, GAMEVAR_SYSTEM | GAMEVAR_RAWQ16PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("camerasect",(intptr_t)&ud.camerasect, GAMEVAR_SYSTEM | GAMEVAR_INT16PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("cameradist",(intptr_t)&g_cameraDistance, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("cameraclock",(intptr_t)&g_cameraClock, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_SYNCCHECK);

    // Prediction
    Gv_NewVar("myx",(intptr_t)&predictedPlayer.pos.x, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("myy",(intptr_t)&predictedPlayer.pos.y, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("myz",(intptr_t)&predictedPlayer.pos.z, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("omyx",(intptr_t)&predictedPlayer.opos.x, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("omyy",(intptr_t)&predictedPlayer.opos.y, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("omyz",(intptr_t)&predictedPlayer.opos.z, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("myxvel",(intptr_t)&predictedPlayer.vel.x, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("myyvel",(intptr_t)&predictedPlayer.vel.y, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("myzvel",(intptr_t)&predictedPlayer.vel.z, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_SYNCCHECK);

    Gv_NewVar("myhoriz",(intptr_t)&predictedPlayer.q16horiz, GAMEVAR_SYSTEM | GAMEVAR_Q16PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("myhorizoff",(intptr_t)&predictedPlayer.q16horizoff, GAMEVAR_SYSTEM | GAMEVAR_Q16PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("omyhoriz",(intptr_t)&predictedPlayer.oq16horiz, GAMEVAR_SYSTEM | GAMEVAR_Q16PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("omyhorizoff",(intptr_t)&predictedPlayer.oq16horizoff, GAMEVAR_SYSTEM | GAMEVAR_Q16PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("myang",(intptr_t)&predictedPlayer.q16ang, GAMEVAR_SYSTEM | GAMEVAR_Q16PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("omyang",(intptr_t)&predictedPlayer.oq16ang, GAMEVAR_SYSTEM | GAMEVAR_Q16PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("mycursectnum",(intptr_t)&predictedPlayer.cursectnum, GAMEVAR_SYSTEM | GAMEVAR_INT16PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("myjumpingcounter",(intptr_t)&predictedPlayer.jumping_counter, GAMEVAR_SYSTEM | GAMEVAR_INT16PTR | GAMEVAR_SYNCCHECK);

    Gv_NewVar("myjumpingtoggle",(intptr_t)&predictedPlayer.jumping_toggle, GAMEVAR_SYSTEM | GAMEVAR_INT8PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("myonground",(intptr_t)&predictedPlayer.on_ground, GAMEVAR_SYSTEM | GAMEVAR_INT8PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("myhardlanding",(intptr_t)&predictedPlayer.hard_landing, GAMEVAR_SYSTEM | GAMEVAR_INT8PTR | GAMEVAR_SYNCCHECK);
    Gv_NewVar("myreturntocenter",(intptr_t)&predictedPlayer.return_to_center, GAMEVAR_SYSTEM | GAMEVAR_INT8PTR | GAMEVAR_SYNCCHECK);

    Gv_NewVar("predicting", (intptr_t)&oldnet_predicting, GAMEVAR_READONLY | GAMEVAR_SYSTEM | GAMEVAR_INT32PTR);
    // ---

    Gv_NewVar("display_mirror",(intptr_t)&display_mirror, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_READONLY | GAMEVAR_SYNCCHECK);
    Gv_NewVar("randomseed",(intptr_t)&randomseed, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR);

    Gv_NewVar("NUMWALLS",(intptr_t)&numwalls, GAMEVAR_SYSTEM | GAMEVAR_INT16PTR | GAMEVAR_READONLY);
    Gv_NewVar("NUMSECTORS",(intptr_t)&numsectors, GAMEVAR_SYSTEM | GAMEVAR_INT16PTR | GAMEVAR_READONLY);
    Gv_NewVar("Numsprites", (intptr_t)&Numsprites, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR | GAMEVAR_READONLY);

    Gv_NewVar("lastsavepos",(intptr_t)&g_lastSaveSlot, GAMEVAR_SYSTEM | GAMEVAR_INT32PTR);

    Gv_NewVar("numteams", (intptr_t)&numTeams, GAMEVAR_SYSTEM | GAMEVAR_INT8PTR | GAMEVAR_READONLY);

# ifdef USE_OPENGL
    Gv_NewVar("rendmode", (intptr_t)&rendmode, GAMEVAR_READONLY | GAMEVAR_INT32PTR | GAMEVAR_SYSTEM | GAMEVAR_SYNCCHECK);
# else
    Gv_NewVar("rendmode", 0, GAMEVAR_READONLY | GAMEVAR_SYSTEM);
# endif

    // SYSTEM_GAMEARRAY
    Gv_NewArray("gotpic", (void*)&gotpic[0], MAXTILES, GAMEARRAY_SYSTEM | GAMEARRAY_BITMAP);
    Gv_NewArray("gotsector", (void*)&gotsector[0], MAXSECTORS, GAMEARRAY_SYSTEM | GAMEARRAY_BITMAP);
    //Gv_NewArray("radiusdmgstatnums", (void*)&g_radiusDmgStatnums[0], MAXSTATUS, GAMEARRAY_SYSTEM | GAMEARRAY_BITMAP);
    Gv_NewArray("show2dsector", (void*)&show2dsector[0], MAXSECTORS, GAMEARRAY_SYSTEM | GAMEARRAY_BITMAP);
    Gv_NewArray("tilesizx", (void*)&tilesiz[0].x, MAXTILES, GAMEARRAY_SYSTEM | GAMEARRAY_STRIDE2 | GAMEARRAY_READONLY | GAMEARRAY_INT16);
    Gv_NewArray("tilesizy", (void*)&tilesiz[0].y, MAXTILES, GAMEARRAY_SYSTEM | GAMEARRAY_STRIDE2 | GAMEARRAY_READONLY | GAMEARRAY_INT16);
}

void Gv_Init(void)
{
    // only call ONCE

    //  LOG_F("Initializing game variables\n");
    //AddLog("Gv_Init");

    Gv_AddSystemVars();
    Gv_InitWeaponPointers();
    Gv_ResetSystemDefaults();
}

void Gv_InitWeaponPointers(void)
{
    int i;
    char aszBuf[64];
    // called from game Init AND when level is loaded...

    //AddLog("Gv_InitWeaponPointers");

    for (i = (MAX_WEAPONS - 1); i >= 0; i--)
    {
        Bsprintf(aszBuf, "WEAPON%d_CLIP", i);
        aplWeaponClip[i] = Gv_GetVarDataPtr(aszBuf);
        if (!aplWeaponClip[i])
        {
            LOG_F(ERROR, "NULL weapon!  WTF?!");
            // exit(0);
            G_Shutdown();
        }
        Bsprintf(aszBuf, "WEAPON%d_RELOAD", i);
        aplWeaponReload[i] = Gv_GetVarDataPtr(aszBuf);

        Bsprintf(aszBuf, "WEAPON%d_FIREDELAY", i);
        aplWeaponFireDelay[i] = Gv_GetVarDataPtr(aszBuf);

        Bsprintf(aszBuf, "WEAPON%d_TOTALTIME", i);
        aplWeaponTotalTime[i] = Gv_GetVarDataPtr(aszBuf);

        Bsprintf(aszBuf, "WEAPON%d_HOLDDELAY", i);
        aplWeaponHoldDelay[i] = Gv_GetVarDataPtr(aszBuf);

        Bsprintf(aszBuf, "WEAPON%d_FLAGS", i);
        aplWeaponFlags[i] = Gv_GetVarDataPtr(aszBuf);

        Bsprintf(aszBuf, "WEAPON%d_SHOOTS", i);
        aplWeaponShoots[i] = Gv_GetVarDataPtr(aszBuf);

        Bsprintf(aszBuf, "WEAPON%d_SPAWNTIME", i);
        aplWeaponSpawnTime[i] = Gv_GetVarDataPtr(aszBuf);

        Bsprintf(aszBuf, "WEAPON%d_SPAWN", i);
        aplWeaponSpawn[i] = Gv_GetVarDataPtr(aszBuf);

        Bsprintf(aszBuf, "WEAPON%d_SHOTSPERBURST", i);
        aplWeaponShotsPerBurst[i] = Gv_GetVarDataPtr(aszBuf);

        Bsprintf(aszBuf, "WEAPON%d_WORKSLIKE", i);
        aplWeaponWorksLike[i] = Gv_GetVarDataPtr(aszBuf);

        Bsprintf(aszBuf, "WEAPON%d_INITIALSOUND", i);
        aplWeaponInitialSound[i] = Gv_GetVarDataPtr(aszBuf);

        Bsprintf(aszBuf, "WEAPON%d_FIRESOUND", i);
        aplWeaponFireSound[i] = Gv_GetVarDataPtr(aszBuf);

        Bsprintf(aszBuf, "WEAPON%d_SOUND2TIME", i);
        aplWeaponSound2Time[i] = Gv_GetVarDataPtr(aszBuf);

        Bsprintf(aszBuf, "WEAPON%d_SOUND2SOUND", i);
        aplWeaponSound2Sound[i] = Gv_GetVarDataPtr(aszBuf);

        Bsprintf(aszBuf, "WEAPON%d_RELOADSOUND1", i);
        aplWeaponReloadSound1[i] = Gv_GetVarDataPtr(aszBuf);

        Bsprintf(aszBuf, "WEAPON%d_RELOADSOUND2", i);
        aplWeaponReloadSound2[i] = Gv_GetVarDataPtr(aszBuf);

        Bsprintf(aszBuf, "WEAPON%d_SELECTSOUND", i);
        aplWeaponSelectSound[i] = Gv_GetVarDataPtr(aszBuf);

        Bsprintf(aszBuf, "WEAPON%d_FLASHCOLOR", i);
        aplWeaponFlashColor[i] = Gv_GetVarDataPtr(aszBuf);
    }
}

void Gv_RefreshPointers(void)
{
    gv_fx.bind();
    aGameVars[Gv_GetVarIndex("LEVEL")].lValue = (intptr_t)&ud.level_number;
    aGameVars[Gv_GetVarIndex("VOLUME")].lValue = (intptr_t)&ud.volume_number;

    aGameVars[Gv_GetVarIndex("COOP")].lValue = (intptr_t)&ud.coop;
    aGameVars[Gv_GetVarIndex("MULTIMODE")].lValue = (intptr_t)&ud.multimode;

    aGameVars[Gv_GetVarIndex("myconnectindex")].lValue = (intptr_t)&myconnectindex;
    aGameVars[Gv_GetVarIndex("screenpeek")].lValue = (intptr_t)&screenpeek;
    aGameVars[Gv_GetVarIndex("currentweapon")].lValue = (intptr_t)&g_currentweapon;
    aGameVars[Gv_GetVarIndex("gs")].lValue = (intptr_t)&g_gs;
    aGameVars[Gv_GetVarIndex("looking_arc")].lValue = (intptr_t)&g_looking_arc;
    aGameVars[Gv_GetVarIndex("gun_pos")].lValue = (intptr_t)&g_gun_pos;
    aGameVars[Gv_GetVarIndex("weapon_xoffset")].lValue = (intptr_t)&g_weapon_xoffset;
    aGameVars[Gv_GetVarIndex("weaponcount")].lValue = (intptr_t)&g_kb;
    aGameVars[Gv_GetVarIndex("looking_angSR1")].lValue = (intptr_t)&g_looking_angSR1;
    aGameVars[Gv_GetVarIndex("xdim")].lValue = (intptr_t)&xdim;
    aGameVars[Gv_GetVarIndex("ydim")].lValue = (intptr_t)&ydim;
    aGameVars[Gv_GetVarIndex("windowx1")].lValue = (intptr_t)&windowxy1.x;
    aGameVars[Gv_GetVarIndex("windowx2")].lValue = (intptr_t)&windowxy2.x;
    aGameVars[Gv_GetVarIndex("windowy1")].lValue = (intptr_t)&windowxy1.y;
    aGameVars[Gv_GetVarIndex("windowy2")].lValue = (intptr_t)&windowxy2.y;
    aGameVars[Gv_GetVarIndex("totalclock")].lValue = (intptr_t)&totalclock;
    //aGameVars[Gv_GetVarIndex("lastvisinc")].lValue = (intptr_t)&lastvisinc;
    aGameVars[Gv_GetVarIndex("numsectors")].lValue = (intptr_t)&numsectors;
    aGameVars[Gv_GetVarIndex("numplayers")].lValue = (intptr_t)&numplayers;
    aGameVars[Gv_GetVarIndex("current_menu")].lValue = (intptr_t)&g_currentMenu;
    aGameVars[Gv_GetVarIndex("automapping")].lValue = (intptr_t)&automapping;
    aGameVars[Gv_GetVarIndex("viewingrange")].lValue = (intptr_t)&viewingrange;
    aGameVars[Gv_GetVarIndex("yxaspect")].lValue = (intptr_t)&yxaspect;
    aGameVars[Gv_GetVarIndex("gravitationalconstant")].lValue = (intptr_t)&g_spriteGravity;
    aGameVars[Gv_GetVarIndex("gametype_flags")].lValue = (intptr_t)&Gametypes[ud.coop].flags;
    aGameVars[Gv_GetVarIndex("framerate")].lValue = (intptr_t)&g_currentFrameRate;

    aGameVars[Gv_GetVarIndex("camerax")].lValue = (intptr_t)&ud.camerapos.x;
    aGameVars[Gv_GetVarIndex("cameray")].lValue = (intptr_t)&ud.camerapos.y;
    aGameVars[Gv_GetVarIndex("cameraz")].lValue = (intptr_t)&ud.camerapos.z;
    aGameVars[Gv_GetVarIndex("cameraang")].lValue = (intptr_t)&ud.cameraq16ang;
    aGameVars[Gv_GetVarIndex("cameraq16ang")].lValue = (intptr_t)&ud.cameraq16ang;
    aGameVars[Gv_GetVarIndex("camerahoriz")].lValue = (intptr_t)&ud.cameraq16horiz; // XXX FIXME
    aGameVars[Gv_GetVarIndex("cameraq16horiz")].lValue = (intptr_t)&ud.cameraq16horiz; // XXX FIXME
    aGameVars[Gv_GetVarIndex("camerasect")].lValue = (intptr_t)&ud.camerasect;
    aGameVars[Gv_GetVarIndex("cameradist")].lValue = (intptr_t)&g_cameraDistance;
    aGameVars[Gv_GetVarIndex("cameraclock")].lValue = (intptr_t)&g_cameraClock;

    // Prediction
    aGameVars[Gv_GetVarIndex("myx")].lValue = (intptr_t)&predictedPlayer.pos.x;
    aGameVars[Gv_GetVarIndex("myy")].lValue = (intptr_t)&predictedPlayer.pos.y;
    aGameVars[Gv_GetVarIndex("myz")].lValue = (intptr_t)&predictedPlayer.pos.z;
    aGameVars[Gv_GetVarIndex("omyx")].lValue = (intptr_t)&predictedPlayer.opos.x;
    aGameVars[Gv_GetVarIndex("omyy")].lValue = (intptr_t)&predictedPlayer.opos.y;
    aGameVars[Gv_GetVarIndex("omyz")].lValue = (intptr_t)&predictedPlayer.opos.z;
    aGameVars[Gv_GetVarIndex("myxvel")].lValue = (intptr_t)&predictedPlayer.vel.x;
    aGameVars[Gv_GetVarIndex("myyvel")].lValue = (intptr_t)&predictedPlayer.vel.y;
    aGameVars[Gv_GetVarIndex("myzvel")].lValue = (intptr_t)&predictedPlayer.vel.z;

    aGameVars[Gv_GetVarIndex("myhoriz")].lValue = (intptr_t)&predictedPlayer.q16horiz;
    aGameVars[Gv_GetVarIndex("myhorizoff")].lValue = (intptr_t)&predictedPlayer.q16horizoff;
    aGameVars[Gv_GetVarIndex("omyhoriz")].lValue = (intptr_t)&predictedPlayer.oq16horiz;
    aGameVars[Gv_GetVarIndex("omyhorizoff")].lValue = (intptr_t)&predictedPlayer.oq16horizoff;
    aGameVars[Gv_GetVarIndex("myang")].lValue = (intptr_t)&predictedPlayer.q16ang;
    aGameVars[Gv_GetVarIndex("omyang")].lValue = (intptr_t)&predictedPlayer.oq16ang;
    aGameVars[Gv_GetVarIndex("mycursectnum")].lValue = (intptr_t)&predictedPlayer.cursectnum;
    aGameVars[Gv_GetVarIndex("myjumpingcounter")].lValue = (intptr_t)&predictedPlayer.jumping_counter;

    aGameVars[Gv_GetVarIndex("myjumpingtoggle")].lValue = (intptr_t)&predictedPlayer.jumping_toggle;
    aGameVars[Gv_GetVarIndex("myonground")].lValue = (intptr_t)&predictedPlayer.on_ground;
    aGameVars[Gv_GetVarIndex("myhardlanding")].lValue = (intptr_t)&predictedPlayer.hard_landing;
    aGameVars[Gv_GetVarIndex("myreturntocenter")].lValue = (intptr_t)&predictedPlayer.return_to_center;

    aGameVars[Gv_GetVarIndex("predicting")].lValue = (intptr_t)&oldnet_predicting;
    // ---

    aGameVars[Gv_GetVarIndex("display_mirror")].lValue = (intptr_t)&display_mirror;
    aGameVars[Gv_GetVarIndex("randomseed")].lValue = (intptr_t)&randomseed;

    aGameVars[Gv_GetVarIndex("NUMWALLS")].lValue = (intptr_t)&numwalls;
    aGameVars[Gv_GetVarIndex("NUMSECTORS")].lValue = (intptr_t)&numsectors;
    aGameVars[Gv_GetVarIndex("Numsprites")].lValue = (intptr_t)&Numsprites;

    aGameVars[Gv_GetVarIndex("lastsavepos")].lValue = (intptr_t)&g_lastSaveSlot;

    aGameVars[Gv_GetVarIndex("numteams")].lValue = (intptr_t)&numTeams;

# ifdef USE_OPENGL
    aGameVars[Gv_GetVarIndex("rendmode")].lValue = (intptr_t)&rendmode;
# endif

    // System GameArrays
    aGameArrays[Gv_GetArrayIndex("gotpic")].pValues = (intptr_t*)&gotpic[0];
    aGameArrays[Gv_GetArrayIndex("tilesizx")].pValues = (intptr_t*)&tilesiz[0].x;
    aGameArrays[Gv_GetArrayIndex("tilesizy")].pValues = (intptr_t*)&tilesiz[0].y;

    // NNBuild: these too point into this program. A saved game (and the late
    // join's snapshot) holds the host's addresses; a player in a web browser
    // has others, and the first script that read DMFLAGS crashed there.
    aGameVars[Gv_GetVarIndex("DMFLAGS")].lValue = (intptr_t)&ud.dmflags;
    aGameArrays[Gv_GetArrayIndex("gotsector")].pValues = (intptr_t*)&gotsector[0];
    aGameArrays[Gv_GetArrayIndex("show2dsector")].pValues = (intptr_t*)&show2dsector[0];
}
