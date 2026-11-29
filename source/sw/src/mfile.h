//-------------------------------------------------------------------------
/*
Copyright (C) 1997, 2005 - 3D Realms Entertainment

This file is part of Shadow Warrior version 1.2

Shadow Warrior is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.

Original Source: 1997 - Frank Maddin and Jim Norwood
Prepared for public release: 03/28/2005 - Charlie Wiederhold, 3D Realms
*/
//-------------------------------------------------------------------------

#ifndef mfile_h_
#define mfile_h_

#include "compat.h"
#include "cache1d.h"

// What a saved game is written to and read from.  It is a file on disk, as it
// always was, or a block of memory: the state a host sends to a player who
// joins a match that is already running (see latejoin.cpp) never touches the
// disk.  A file is compressed by the engine as it is written; memory is plain.
struct MFILE
{
    buildvfs_FILE wfp;      // file being written, or NULL
    buildvfs_kfd  rfd;      // file being read, or buildvfs_kfd_invalid
    uint8_t      *mem;      // memory being written (owned) or read (borrowed)
    size_t        size;     // bytes written so far, or bytes there are to read
    size_t        cap;      // bytes allocated for writing
    size_t        pos;      // read position
    int           ismem;
    int           err;      // a read ran past the end
};

typedef MFILE *MFILE_WRITE;
typedef MFILE *MFILE_READ;

MFILE *MF_OpenWrite(const char *name);
MFILE *MF_OpenRead(const char *name);
MFILE *MF_OpenMemWrite(void);
MFILE *MF_OpenMemRead(const uint8_t *data, size_t size);
void   MF_Write(const void *ptr, size_t size, size_t num, MFILE *f);
void   MF_Read(void *ptr, size_t size, size_t num, MFILE *f);
// Takes the memory written so far; the caller frees it with Xfree.
uint8_t *MF_TakeMem(MFILE *f, size_t *size);
void   MF_Close(MFILE *f);

#define MREAD(ptr, size, num,handle) MF_Read((ptr),(size),(num),(handle))
#define MWRITE(ptr, size, num,handle) MF_Write((ptr),(size),(num),(handle))
#define MOPEN_WRITE(name) MF_OpenWrite(name)
#define MOPEN_READ(name) MF_OpenRead(name)
#define MCLOSE_WRITE(handle) MF_Close(handle)
#define MCLOSE_READ(handle) MF_Close(handle)
#define MOPEN_WRITE_ERR NULL
#define MOPEN_READ_ERR NULL

#endif
