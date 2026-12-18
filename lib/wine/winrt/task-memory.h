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

#ifndef TASK_MEMORY_HELPERS_ONLY
/* Wine's process-wide task allocator, without IMallocSpy dispatch. */
static HRESULT WINAPI task_query(IMalloc *iface,REFIID iid,void **out)
{
    if (!iid || !out) return E_POINTER;
    *out=NULL;
    if ((iid->Data1!=0 && iid->Data1!=2) || iid->Data2 || iid->Data3 ||
        iid->Data4[0]!=0xc0 || iid->Data4[7]!=0x46) return E_NOINTERFACE;
    for (unsigned i=1;i<7;i++) if (iid->Data4[i]) return E_NOINTERFACE;
    *out=iface;
    return S_OK;
}
static ULONG WINAPI task_add(IMalloc *iface) { return 2; }
static ULONG WINAPI task_release(IMalloc *iface) { return 1; }
static void *WINAPI task_alloc(IMalloc *iface,SIZE_T size) { return CoTaskMemAlloc(size); }
static void *WINAPI task_realloc(IMalloc *iface,void *mem,SIZE_T size) { return CoTaskMemRealloc(mem,size); }
static void WINAPI task_free(IMalloc *iface,void *mem) { CoTaskMemFree(mem); }
static SIZE_T WINAPI task_size(IMalloc *iface,void *mem) { return HeapSize(GetProcessHeap(),0,mem); }
static INT WINAPI task_did_alloc(IMalloc *iface,void *mem) { return HeapValidate(GetProcessHeap(),0,mem); }
static void WINAPI task_minimize(IMalloc *iface) {}
static const IMallocVtbl task_methods={
    task_query,task_add,task_release,task_alloc,task_realloc,task_free,task_size,task_did_alloc,task_minimize
};
static IMalloc task_allocator={&task_methods};
HRESULT WINAPI CoGetMalloc(DWORD context,IMalloc **out)
{
    if (!out) return E_POINTER;
    *out=NULL;
    if (context!=MEMCTX_TASK) return E_INVALIDARG;
    *out=&task_allocator;
    return S_OK;
}
#endif
