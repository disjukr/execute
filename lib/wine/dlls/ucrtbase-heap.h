/* Shared guest heap bindings for Wine MSVCRT and UCRT.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifdef _WIN64
/* UCRT uses one process heap throughout its lifetime. An import can be
 * called during initialization, before our own DllMain has run. */
static HANDLE crt_heap;
static HANDLE crt_process_heap(void)
{
    HANDLE heap = __atomic_load_n(&crt_heap, __ATOMIC_ACQUIRE);
    return heap ? heap : GetProcessHeap();
}
#else
static HANDLE crt_process_heap(void) { return GetProcessHeap(); }
#endif

static void *msvcrt_heap_alloc(DWORD flags, size_t size)
{
    return HeapAlloc(crt_process_heap(), flags, size);
}

static void *msvcrt_heap_realloc(DWORD flags, void *block, size_t size)
{
    return HeapReAlloc(crt_process_heap(), flags, block, size);
}

static BOOL msvcrt_heap_free(void *block)
{
    return !block || HeapFree(crt_process_heap(), 0, block);
}
