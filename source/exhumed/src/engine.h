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

#ifndef __engine_h__
#define __engine_h__

#include "compat.h"
#include "build.h"
#include "pragmas.h"
#include "typedefs.h"
#include "trigdat.h"
#include "osd.h"

#define kMaxTiles	6144
#define kMaxSprites 4096
// NNBuild: the engine's own limits (MAXSECTORSV8 / MAXWALLSV8); the DOS
// game's 1024 / 8192 capped what the Kex converter could cut a level into.
// kMaxWalls stays a power of two: move.cpp masks a wall index with it.
#define kMaxSectors 4096
#define kMaxWalls   16384
#define kMaxTiles   6144
#define kMaxVoxels	4096

enum
{
	kStatIgnited = 404
};

#define kMaxSpritesOnscreen		1024

#define kMaxPalookups 256
#define kMaxStatus   1024
//#define MAXPSKYTILES 256

typedef spritetype SPRITE;
typedef sectortype SECTOR;
typedef walltype WALL;


static inline int Sin(int angle)
{
    return sintable[angle & kAngleMask];
}

static inline int Cos(int angle)
{
    return sintable[(angle + 512) & kAngleMask];
}

int movesprite(short spritenum, int dx, int dy, int dz, int ceildist, int flordist, unsigned int clipmask);
void overwritesprite(int thex, int they, short tilenum, signed char shade, char stat, char dapalnum);
void precache(char const *title);
void resettiming();
int PrintHudLines(int row, const char *text, int lastRow);
void PrintMenuField(int y, int width, const char *text);
void printext(int x, int y, const char* buffer, short tilenum);
void kensetpalette(unsigned char *vgapal);

#endif
