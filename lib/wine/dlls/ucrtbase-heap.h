/* Shared guest heap bindings for Wine MSVCRT and UCRT.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static void *msvcrt_heap_alloc(DWORD flags, size_t size)
{
    return HeapAlloc(GetProcessHeap(), flags, size);
}

static void *msvcrt_heap_realloc(DWORD flags, void *block, size_t size)
{
    return HeapReAlloc(GetProcessHeap(), flags, block, size);
}

static BOOL msvcrt_heap_free(void *block)
{
    return !block || HeapFree(GetProcessHeap(), 0, block);
}
