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

#ifndef __random_h__
#define __random_h__
#include "compat.h"

void InitRandom();
int RandomBit();
char RandomByte();
uint16_t RandomWord();
int RandomLong();
int RandomSize(int nSize);
// KEX reads words/longs as unsigned byte streams.  Keep this separate from
// the historical classic helpers, whose char-promotion behavior is part of
// their established compatibility surface.
uint16_t KexRandomWord();
uint32_t KexRandomLong();
// kexSlaveRandomizer::Max(n): an unbiased full-word selection in [0,n).
// This is for remaster behavior only; classic code keeps its historical RNG.
int KexRandomMax(int max);
// The synced RNG cursor. NNBuild multiplayer folds it into the per-tick
// state CRC: two machines that have consumed randomness differently have
// already desynced, even if nothing has visibly moved apart yet.
int RandomGetSeed();
void RandomTestSpoil();
void RandomSetSeed(int nSeed);

#endif
