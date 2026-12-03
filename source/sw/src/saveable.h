//-------------------------------------------------------------------------
/*
 Copyright (C) 2005 Jonathon Fowler <jf@jonof.id.au>

 This file is part of JFShadowWarrior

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
 */
//-------------------------------------------------------------------------

#ifndef SAVEABLE_H
#define SAVEABLE_H

#include "compat.h"

typedef void *saveable_code;

typedef struct
{
    void *base;
    unsigned int size;
    // The size of one element when the object is an array (of arrays), else
    // the object's size: a pointer into it is sent to a player who joins a
    // running match as an element and a place in it, which mean the same in
    // 32-bit and 64-bit programs where a byte offset need not (save.cpp).
    unsigned int elemSize;
} saveable_data;

typedef struct
{
    saveable_code *code;
    unsigned int numcode;

    saveable_data *data;
    unsigned int numdata;
} saveable_module;

template <typename T>
static FORCE_INLINE constexpr enable_if_t<!std::is_pointer<T>::value, size_t> SAVE_SIZEOF(T const & obj) noexcept
{
    return sizeof(obj);
}

template <typename T>
static FORCE_INLINE constexpr size_t SAVE_ELEMSIZEOF(T const &) noexcept
{
    return sizeof(typename std::remove_all_extents<T>::type);
}

#define SAVE_CODE(s) (void*)(s)
#define SAVE_DATA(s) { (void*)&(s), SAVE_SIZEOF(s), SAVE_ELEMSIZEOF(s) }

#define NUM_SAVEABLE_ITEMS(x) ARRAY_SIZE(x)

typedef struct
{
    unsigned int module;
    unsigned int index;
} savedcodesym;

typedef struct
{
    unsigned int module;
    unsigned int index;
    unsigned int offset;
} saveddatasym;

void Saveable_Init(void);
void Saveable_Init_Dynamic(void);

int Saveable_FindCodeSym(void *ptr, savedcodesym *sym);
int Saveable_FindDataSym(void *ptr, saveddatasym *sym);
unsigned int Saveable_DataElemSize(saveddatasym const *sym);

int Saveable_RestoreCodeSym(savedcodesym *sym, void **ptr);
int Saveable_RestoreDataSym(saveddatasym *sym, void **ptr);

#endif
