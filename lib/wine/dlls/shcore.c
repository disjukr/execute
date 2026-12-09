/* Guest bindings for Wine Shcore's memory stream.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define WIN32_LEAN_AND_MEAN
#define _CRTBLD
#define COBJMACROS
#define CONST_VTABLE
#include <windows.h>
#include <stdint.h>
#include <string.h>
#include <initguid.h>
#include <objidl.h>

#define TRACE(...) ((void)0)
#define WARN(...) ((void)0)

static void *stream_alloc(size_t size)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size ? size : 1);
}

static void stream_free(void *ptr)
{
    HeapFree(GetProcessHeap(), 0, ptr);
}

/* The stream can shrink to zero while retaining an allocated backing buffer. */
static void *stream_recalloc(void *ptr, size_t count, size_t size)
{
    void *resized;
    if (size && count > SIZE_MAX / size) return NULL;
    size *= count;
    if (!ptr) return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size ? size : 1);
    resized = HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, ptr, size ? size : 1);
    if (resized && !size) *(BYTE *)resized = 0;
    return resized;
}

#define malloc stream_alloc
#define free stream_free
#define _recalloc stream_recalloc
#include "wine-functions.inc"
#include "wine-shcore-memory-stream.inc"
