// The MIT License (MIT)
//
// 	Copyright (c) 2017-2021 Sergey Makeev
//
// 	Permission is hereby granted, free of charge, to any person obtaining a copy
// 	of this software and associated documentation files (the "Software"), to deal
// 	in the Software without restriction, including without limitation the rights
// 	to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// 	copies of the Software, and to permit persons to whom the Software is
// 	furnished to do so, subject to the following conditions:
//
//      The above copyright notice and this permission notice shall be included in
// 	all copies or substantial portions of the Software.
//
// 	THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// 	IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// 	FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// 	AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// 	LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// 	OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// 	THE SOFTWARE.


#if defined(USE_MIMALLOC) && !defined(__APPLE__)
// libc++ stores per-thread bookkeeping in pthread TLS. On macOS its TLS
// destructor releases that bookkeeping through the system allocator, so a
// process-wide mimalloc operator new/delete override corrupts shutdown for
// worker threads (notably Shadow Warrior's audio pool). Keep mimalloc's
// explicit allocation API, but let macOS use its matching C++ allocator.
# include "mimalloc-new-delete.h"
#endif

#include "compat.h"

#include "smmalloc.h"
#include <cstdlib>
#include <stdlib.h>

// NNBuild: the web build has no mimalloc. Its big blocks are malloc()'s own
// there, as mimalloc's are on the desktop (posix_memalign, no header in front):
// code that frees with free() a block the X functions gave (glue/nnbstate.h's
// states, written in a block of the game's), or with Xfree() one of malloc(),
// frees that block. With a header, free() freed a pointer inside a block and
// Xfree() whatever word lay in front of malloc()'s block: the web build's heap
// was broken, and memory lost, at random (Redneck Rampage ran out of it in
// half a minute of zero ping, NNBuild 1.0.58).
#if !defined(MIMALLOC_OVERRIDE_H) && defined(__EMSCRIPTEN__)
# define SM_PLAIN_MALLOC
# include <malloc.h>   // malloc_usable_size
#endif

#if !defined(MIMALLOC_OVERRIDE_H) && !defined(SM_PLAIN_MALLOC)
struct Header
{
    void* p;
    size_t size;
};
#endif

sm::GenericAllocator::TInstance sm::GenericAllocator::Invalid() { return nullptr; }

bool sm::GenericAllocator::IsValid(TInstance instance)
{
    SMMALLOC_UNUSED(instance);
    return true;
}

sm::GenericAllocator::TInstance sm::GenericAllocator::Create() { return nullptr; }

void sm::GenericAllocator::Destroy(sm::GenericAllocator::TInstance instance) { SMMALLOC_UNUSED(instance); }

void* sm::GenericAllocator::Alloc(sm::GenericAllocator::TInstance instance, size_t bytesCount, size_t alignment)
{
    SMMALLOC_UNUSED(instance);
#ifdef MIMALLOC_OVERRIDE_H
    return mi_malloc_aligned(bytesCount, alignment);
#elif defined(SM_PLAIN_MALLOC)
    if (alignment < sm::Allocator::kMinValidAlignment)
        alignment = sm::Allocator::kMinValidAlignment;
    void* p = nullptr;
    return posix_memalign(&p, alignment, bytesCount ? bytesCount : 1) == 0 ? p : nullptr;
#else
    if (alignment < sm::Allocator::kMinValidAlignment)
    {
        alignment = sm::Allocator::kMinValidAlignment;
    }
    void* p;
    void** p2;
    size_t offset = alignment - 1 + sizeof(Header);
    if ((p = (void*)std::malloc(bytesCount + offset)) == NULL)
    {
        return NULL;
    }
    p2 = (void**)(((size_t)(p) + offset) & ~(alignment - 1));

    Header* h = reinterpret_cast<Header*>(reinterpret_cast<char*>(p2) - sizeof(Header));
    h->p = p;
    h->size = bytesCount;
    return p2;
#endif
}

void sm::GenericAllocator::Free(sm::GenericAllocator::TInstance instance, void* p)
{
    SMMALLOC_UNUSED(instance);
#ifdef MIMALLOC_OVERRIDE_H
    mi_free(p);
#elif defined(SM_PLAIN_MALLOC)
    std::free(p);
#else
    if (!p)
    {
        return;
    }
    Header* h = reinterpret_cast<Header*>(reinterpret_cast<char*>(p) - sizeof(Header));
    std::free(h->p);
#endif
}

void* sm::GenericAllocator::Realloc(sm::GenericAllocator::TInstance instance, void* p, size_t bytesCount, size_t alignment)
{
    SMMALLOC_UNUSED(instance);

#ifdef MIMALLOC_OVERRIDE_H
    return mi_realloc_aligned(p, bytesCount, alignment);
#else
    void* p2 = Alloc(instance, bytesCount, alignment);
    if (!p2)
    {
        // https://en.cppreference.com/w/c/memory/realloc
        // If there is not enough memory, the old memory block is not freed and null pointer is returned.
        return nullptr;
    }

    if (p)
    {
        size_t oldBlockSize = GetUsableSpace(instance, p);
        std::memmove(p2, p, std::min(oldBlockSize, bytesCount));
    }

    Free(instance, p);
    return p2;
#endif
}

size_t sm::GenericAllocator::GetUsableSpace(sm::GenericAllocator::TInstance instance, void* p)
{
    SMMALLOC_UNUSED(instance);

#ifdef MIMALLOC_OVERRIDE_H
    return mi_usable_size(p);
#elif defined(SM_PLAIN_MALLOC)
    return p ? malloc_usable_size(p) : 0;
#else
    if (!p)
    {
        return 0;
    }

    Header* h = reinterpret_cast<Header*>(reinterpret_cast<char*>(p) - sizeof(Header));
    return h->size;
#endif
}
