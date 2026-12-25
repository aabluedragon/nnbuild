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

#ifndef __input_h__
#define __input_h__

#include "compat.h"

enum {
    kButtonJump = 0x1,
    kButtonMenu = 0x2, // An opponent is using a menu or chat
    kButtonOpen = 0x4,
    kButtonFire = 0x8,
    kButtonCrouch = 0x10,
    kButtonCheatGuns = 0x20,
    kButtonCheatGodMode = 0x40,
    kButtonCheatKeys = 0x80,
    kButtonCheatItems = 0x100,
    // NNBuild: four bits no key uses say how many ticks old the player's view
    // was when it made this input (lag compensation, glue/nnbrewind.h; set and
    // read in nnbnet.cpp). The weapon keys are the three bits above them.
    kButtonRewindShift = 9,
    kButtonRewindMask = 0xF << 9,
};

// 32 bytes
struct PlayerInput // TODO consider adjusting this for demo compatibility
{
    int xVel;
    int yVel;
    // short nAngle;
    fix16_t nAngle;
    uint16_t buttons;
    short nTarget;
    // uint8_t horizon;
    fix16_t horizon;
    int8_t nItem;
    int h;
    // NNBuild: the match's --zeroping fields (glue/nnbzpfields.h), which the
    // host stamps on every input it plays (nnbnet.cpp). (In the original, a
    // byte of its own demos that nothing read.)
    char i;
    char field_15[11];
};

void InitInput();
void ClearAllKeys();
void WaitNoKey(int nSecs, void (*pFunc) (void));
int WaitAnyKey(int nSecs);

void UpdateInputs();

void ClearSpaceBar(short nPlayer);

void GetLocalInput();
void LogoffPlayer(int nPlayer);
void HideLoggedOffPlayer(int nPlayer);

extern PlayerInput sPlayerInput[];
extern int nNetMoves;

#endif
