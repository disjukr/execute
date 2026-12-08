/* Non-spy task-memory path from pinned Wine dlls/combase/malloc.c.
 * Copyright 1997 Marcus Meissner
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * No separate heap: ownership is shared across these COMBASE entry points
 * and Wine's OLE32/API-set forwarders. IMallocSpy is not exposed here.
 */
void *WINAPI CoTaskMemAlloc(SIZE_T size)
{
    return HeapAlloc(GetProcessHeap(),0,size);
}
void WINAPI CoTaskMemFree(void *mem)
{
    if (mem) HeapFree(GetProcessHeap(),0,mem);
}
void *WINAPI CoTaskMemRealloc(void *mem,SIZE_T size)
{
    if (!mem) return HeapAlloc(GetProcessHeap(),0,size);
    if (size) return HeapReAlloc(GetProcessHeap(),0,mem,size);
    HeapFree(GetProcessHeap(),0,mem);
    return NULL;
}
