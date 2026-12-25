//-------------------------------------------------------------------------
/*
Copyright (C) 2010-2019 EDuke32 developers and contributors
Copyright (C) 2019 sirlemonhead, Nuke.YKT

This file is part of PCExhumed.

PCExhumed is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License version 2
as published by the Free Software Foundation.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
*/
//-------------------------------------------------------------------------

#ifndef __gun_h__
#define __gun_h__

#include "compat.h"
#include "sequence.h"

#define kMaxWeapons		8      // NNBuild: the remaster's Manacle is the eighth

enum
{
    kWeaponSword = 0,
    kWeaponPistol,
    kWeaponM60,
    kWeaponFlamer,
    kWeaponGrenade,
    kWeaponStaff,
    kWeaponRing,
    kWeaponManacle,     // NNBuild: the remaster's eighth weapon (Kex mode)
    kWeaponMummified,
    // The following three entries play the death sequences, in nDeathType order.
    kWeaponDead,
    kWeaponDeadEx,
    kWeaponDeadBrn
};

struct Weapon
{
    short nSeq;
    short b[12]; // seq offsets?
    short nAmmoType;
    short c;
    short bUsesAmmo;
    short bFireUnderwater;
};

extern Weapon WeaponInfo[];

// --zeroping (glue/nnbzeroping.h): this player's own weapon is run ahead of the
// match (gun.cpp; nnbnet.cpp has the inputs: ExNet_RunWeaponAhead).
extern bool g_gunAhead;                 // it is being run: nothing of the match may change
struct PlayerInput;
void Gun_AheadBegin(void);              // from where the match has the player
void Gun_AheadTick(int32_t tick, int32_t moves, PlayerInput const &input, vec3_t const &pos, int sect, int ang);
void Gun_AheadEnd(bool shown);          // shown: the weapon is drawn from the last tick run
void Gun_AheadReset(void);
int32_t Gun_AheadNow(void);             // the tick being run ahead
bool Gun_IsShown(int nPlayer);          // the match's side: what this player's weapon does may have been shown before
int Gun_ViewQuake(void);                // how the view shakes
int Gun_WeaponInHand(void);
// What a shot made where it landed (animation <nAnim>): left out of the picture
// if it was shown before.
void Gun_HideShown(int nPlayer, int nAnim, bool blood);
void Gun_ShowImpact(int nSeq, int nFlags, int nRepeat, int x, int y, int z, int nSector, bool blood);
void ChooseWeapon(int nWeapon);         // from the mouse wheel or the menu: at once, or in a network game with the next input
extern int g_chosenWeapon;              // (that one, plus one)
extern short nTemperature[];

void RestoreMinAmmo(short nPlayer);
void FillWeapons(short nPlayer);
void ResetPlayerWeapons(short nPlayer);
void InitWeapons();
void SelectNextWeapon();
void SelectPreviousWeapon();
void SetNewWeapon(short nPlayer, short nWeapon);
void SetNewWeaponImmediate(short nPlayer, short nWeapon);
void SetNewWeaponIfBetter(short nPlayer, short nWeapon);
void SelectNewWeapon(short nPlayer);
void StopFiringWeapon(short nPlayer);
void FireWeapon(short nPlayer);
void CheckClip(short nPlayer);
void MoveWeapons(short nPlayer);
struct PlayerInput;
void Gun_PreviewFire(int32_t tick, PlayerInput const &input);
void DrawWeapons(int smooth);

#endif
